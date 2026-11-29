
/*
 * Copyright (C) Hanada
 */


#include "ngx_lua_var_store.h"


typedef struct ngx_lua_var_field_s    ngx_lua_var_field_t;
typedef struct ngx_lua_var_binding_s  ngx_lua_var_binding_t;


struct ngx_lua_var_field_s {
    ngx_str_node_t          node;
    ngx_str_t               value;
    ngx_lua_var_field_t    *next;
    unsigned                exposed:1;
};


struct ngx_lua_var_binding_s {
    ngx_rbtree_t            tree;
    ngx_rbtree_node_t       sentinel;
    ngx_lua_var_prefix_t   *prefix;
    ngx_lua_var_binding_t  *next;
    unsigned                complete:1;
};


struct ngx_lua_var_store_s {
    void                   *owner;
    ngx_log_t              *log;
    ngx_lua_var_binding_t  *bindings;
    ngx_lua_var_field_t    *exposed;
};


static void ngx_lua_var_cleanup(void *data);
static ngx_lua_var_field_t *ngx_lua_var_find(ngx_lua_var_binding_t *b,
    ngx_str_t *key, uint32_t hash);


ngx_int_t
ngx_lua_var_valid_name(ngx_str_t *name)
{
    size_t  i;
    u_char  c;

    for (i = 0; i < name->len; i++) {
        c = name->data[i];
        if ((c < 'a' || c > 'z') && (c < '0' || c > '9') && c != '_') {
            return NGX_DECLINED;
        }
    }

    return name->len ? NGX_OK : NGX_DECLINED;
}


ngx_lua_var_prefix_t *
ngx_lua_var_prefix(ngx_array_t *prefixes, ngx_str_t *name)
{
    ngx_uint_t             i;
    ngx_lua_var_prefix_t  *p;

    p = prefixes->elts;

    for (i = 0; i < prefixes->nelts; i++) {
        if (name->len < p[i].name.len) {
            continue;
        }

        if (ngx_strncmp(p[i].name.data, name->data, p[i].name.len) == 0) {
            return &p[i];
        }
    }

    return NULL;
}


ngx_lua_var_store_t *
ngx_lua_var_store(ngx_pool_t *pool, void *owner, ngx_uint_t create)
{
    ngx_pool_cleanup_t   *cln;
    ngx_lua_var_store_t  *store;

    for (cln = pool->cleanup; cln; cln = cln->next) {
        if (cln->handler == ngx_lua_var_cleanup) {
            store = cln->data;
            if (store->owner == owner) {
                return store;
            }
        }
    }

    if (!create) {
        return NULL;
    }

    cln = ngx_pool_cleanup_add(pool, sizeof(ngx_lua_var_store_t));
    if (cln == NULL) {
        return NULL;
    }

    store = cln->data;

    store->owner = owner;
    store->log = pool->log;
    store->bindings = NULL;
    store->exposed = NULL;

    cln->handler = ngx_lua_var_cleanup;

    return store;
}


static void
ngx_lua_var_release(ngx_lua_var_binding_t *b)
{
    ngx_rbtree_node_t    *node;
    ngx_lua_var_field_t  *field;

    while (b->tree.root != b->tree.sentinel) {
        node = ngx_rbtree_min(b->tree.root, b->tree.sentinel);
        ngx_rbtree_delete(&b->tree, node);

        field = (ngx_lua_var_field_t *) node;
        if (!field->exposed) {
            ngx_free(field);
        }
    }

    ngx_free(b);
}


static void
ngx_lua_var_cleanup(void *data)
{
    ngx_lua_var_store_t  *store = data;

    ngx_lua_var_binding_t  *b;
    ngx_lua_var_field_t    *f;

    while (store->bindings) {
        b = store->bindings;
        store->bindings = b->next;
        ngx_lua_var_release(b);
    }

    while (store->exposed) {
        f = store->exposed;
        store->exposed = f->next;
        ngx_free(f);
    }
}


ngx_int_t
ngx_lua_var_lookup(ngx_lua_var_store_t *store, ngx_lua_var_prefix_t *prefix,
    ngx_str_t *key, ngx_variable_value_t *v)
{
    ngx_lua_var_field_t    *f;
    ngx_lua_var_binding_t  *b;

    for (b = store->bindings; b; b = b->next) {
        if (b->prefix != prefix) {
            continue;
        }

        f = ngx_lua_var_find(b, key, ngx_crc32_short(key->data, key->len));
        if (f == NULL) {
            return b->complete ? NGX_OK : NGX_DECLINED;
        }

        if (f->value.data == NULL) {
            return NGX_OK;
        }

        /* Filters may retain these bytes after the binding is replaced. */

        if (!f->exposed) {
            f->exposed = 1;
            f->next = store->exposed;
            store->exposed = f;
        }

        v->valid = 1;
        v->not_found = 0;
        v->len = f->value.len;
        v->data = f->value.data;

        return NGX_OK;
    }

    return NGX_DECLINED;
}


static ngx_lua_var_field_t *
ngx_lua_var_find(ngx_lua_var_binding_t *b, ngx_str_t *key, uint32_t hash)
{
    return (ngx_lua_var_field_t *) ngx_str_rbtree_lookup(&b->tree, key, hash);
}


static ngx_uint_t
ngx_lua_var_equal(ngx_str_t *a, ngx_str_t *b)
{
    return (a->data == NULL) == (b->data == NULL) && a->len == b->len
           && (a->len == 0 || ngx_memcmp(a->data, b->data, a->len) == 0);
}


static ngx_int_t
ngx_lua_var_insert(ngx_lua_var_binding_t *b, ngx_str_t *key, ngx_str_t *value,
    ngx_log_t *log)
{
    u_char               *p;
    uint32_t              hash;
    ngx_lua_var_field_t  *f, *old;

    hash = ngx_crc32_short(key->data, key->len);
    old = ngx_lua_var_find(b, key, hash);

    if (old && ngx_lua_var_equal(&old->value, value)) {
        return NGX_OK;
    }

    f = ngx_alloc(sizeof(ngx_lua_var_field_t) + key->len + value->len, log);
    if (f == NULL) {
        return NGX_ERROR;
    }

    f->node.node.key = hash;
    f->node.str.len = key->len;
    f->node.str.data = (u_char *) (f + 1);
    p = ngx_cpymem(f->node.str.data, key->data, key->len);
    f->value.len = value->len;
    f->value.data = value->data ? p : NULL;

    if (value->len) {
        ngx_memcpy(p, value->data, value->len);
    }

    f->exposed = 0;

    if (old) {
        ngx_rbtree_delete(&b->tree, &old->node.node);
        if (!old->exposed) {
            ngx_free(old);
        }
    }

    ngx_rbtree_insert(&b->tree, &f->node.node);

    return NGX_OK;
}


ngx_int_t
ngx_lua_var_publish(ngx_lua_var_store_t *store, ngx_lua_var_prefix_t *prefix,
    ngx_str_t *key, ngx_keyval_t *fields, size_t n, char **err)
{
    size_t                  i;
    uint32_t                hash;
    ngx_lua_var_field_t    *old, *field;
    ngx_lua_var_binding_t  *b, **slot;

    for (slot = &store->bindings; *slot; slot = &(*slot)->next) {
        if ((*slot)->prefix == prefix) {
            break;
        }
    }

    if (key && *slot) {
        b = *slot;
        if (ngx_lua_var_insert(b, key, &fields->value, store->log) != NGX_OK) {
            goto failed;
        }

        return NGX_OK;
    }

    b = ngx_alloc(sizeof(ngx_lua_var_binding_t), store->log);
    if (b == NULL) {
        goto failed;
    }

    ngx_rbtree_init(&b->tree, &b->sentinel, ngx_str_rbtree_insert_value);

    b->prefix = prefix;
    b->complete = (key == NULL);

    for (i = 0; i < n; i++) {
        if (ngx_lua_var_insert(b, key ? key : &fields[i].key, &fields[i].value,
                               store->log) != NGX_OK)
        {
            ngx_lua_var_release(b);
            goto failed;
        }
    }

    b->next = *slot ? (*slot)->next : NULL;
    if (*slot) {

        /* Keep unchanged values whose addresses nginx may still hold. */

        for (i = 0; i < n; i++) {
            hash = ngx_crc32_short(fields[i].key.data, fields[i].key.len);
            old = ngx_lua_var_find(*slot, &fields[i].key, hash);
            if (old == NULL || !old->exposed
                || !ngx_lua_var_equal(&old->value, &fields[i].value))
            {
                continue;
            }

            field = ngx_lua_var_find(b, &fields[i].key, hash);
            ngx_rbtree_delete(&b->tree, &field->node.node);
            ngx_free(field);

            ngx_rbtree_delete(&(*slot)->tree, &old->node.node);
            old->node.node.key = hash;
            ngx_rbtree_insert(&b->tree, &old->node.node);
        }

        ngx_lua_var_release(*slot);
    }

    *slot = b;

    return NGX_OK;

failed:

    *err = "no memory";
    return NGX_ERROR;
}
