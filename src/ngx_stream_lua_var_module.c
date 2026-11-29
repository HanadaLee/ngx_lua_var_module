
/*
 * Copyright (C) Hanada
 * Copyright 2019-2022 Kong Inc.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *    http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */


#include "ngx_stream_lua_var_module.h"
#include "ngx_lua_var_store.h"


typedef struct {
    ngx_array_t  prefixes;
    ngx_array_t  scalars;
} ngx_stream_lua_var_main_conf_t;


static void *ngx_stream_lua_var_create_main_conf(ngx_conf_t *cf);
static ngx_int_t ngx_stream_lua_var_init(ngx_conf_t *cf);
static ngx_int_t ngx_stream_lua_var_init_module(ngx_cycle_t *cycle);
static char *ngx_stream_lua_var_declare(ngx_conf_t *cf, ngx_command_t *cmd,
    void *conf);
static ngx_int_t ngx_stream_lua_var_member(ngx_stream_session_t *s,
    ngx_stream_variable_value_t *v, uintptr_t data);
static ngx_int_t ngx_stream_lua_var_write(ngx_stream_session_t *s,
    ngx_str_t *name, ngx_keyval_t *fields, size_t n, ngx_uint_t replace,
    char **err);
static char *ngx_stream_lua_load_var_index(ngx_conf_t *cf, ngx_command_t *cmd,
    void *conf);


static ngx_command_t  ngx_stream_lua_var_commands[] = {

    { ngx_string("lua_var"),
      NGX_STREAM_MAIN_CONF|NGX_CONF_TAKE1,
      ngx_stream_lua_var_declare,
      NGX_STREAM_MAIN_CONF_OFFSET,
      0,
      NULL },

    { ngx_string("lua_load_var_index"),
      NGX_STREAM_MAIN_CONF|NGX_STREAM_SRV_CONF|NGX_CONF_TAKE1,
      ngx_stream_lua_load_var_index,
      0,
      0,
      NULL },

      ngx_null_command
};


static ngx_stream_module_t  ngx_stream_lua_var_module_ctx = {
    NULL,                                          /* preconfiguration */
    ngx_stream_lua_var_init,                       /* postconfiguration */

    ngx_stream_lua_var_create_main_conf,           /* create main conf */
    NULL,                                          /* init main conf */

    NULL,                                          /* create srv conf */
    NULL                                           /* merge srv conf */
};


ngx_module_t  ngx_stream_lua_var_module = {
    NGX_MODULE_V1,
    &ngx_stream_lua_var_module_ctx,                /* module context */
    ngx_stream_lua_var_commands,                   /* module directives */
    NGX_STREAM_MODULE,                             /* module type */
    NULL,                                          /* init master */
    ngx_stream_lua_var_init_module,                /* init module */
    NULL,                                          /* init process */
    NULL,                                          /* init thread */
    NULL,                                          /* exit thread */
    NULL,                                          /* exit process */
    NULL,                                          /* exit master */
    NGX_MODULE_V1_PADDING
};


static void *
ngx_stream_lua_var_create_main_conf(ngx_conf_t *cf)
{
    ngx_stream_lua_var_main_conf_t  *mcf;

    mcf = ngx_pcalloc(cf->pool, sizeof(ngx_stream_lua_var_main_conf_t));
    if (mcf == NULL) {
        return NULL;
    }

    if (ngx_array_init(&mcf->prefixes, cf->pool, 1,
                       sizeof(ngx_lua_var_prefix_t))
        != NGX_OK)
    {
        return NULL;
    }

    if (ngx_array_init(&mcf->scalars, cf->pool, 1,
                       sizeof(ngx_stream_variable_t *))
        != NGX_OK)
    {
        return NULL;
    }

    return mcf;
}


static ngx_int_t
ngx_stream_lua_var_not_found(ngx_stream_session_t *s,
    ngx_stream_variable_value_t *v, uintptr_t data)
{
    v->not_found = 1;

    return NGX_OK;
}


static char *
ngx_stream_lua_var_declare(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_stream_lua_var_main_conf_t  *mcf = conf;

    ngx_str_t               name, *args;
    ngx_int_t               index;
    ngx_stream_variable_t  *v, **slot;
    ngx_lua_var_prefix_t   *p;

    args = cf->args->elts;
    name = args[1];

    if (name.len < 2 || name.data[0] != '$') {
        return "requires a variable name";
    }

    name.data++;
    name.len--;

    if (ngx_lua_var_valid_name(&name) != NGX_OK
        || (name.data[0] >= '0' && name.data[0] <= '9'))
    {
        return "has an invalid variable name";
    }

    if (name.data[name.len - 1] == '_') {
        v = ngx_stream_add_variable(cf, &name, NGX_STREAM_VAR_PREFIX
                                               |NGX_STREAM_VAR_NOCACHEABLE);
        if (v == NULL) {
            return NGX_CONF_ERROR;
        }

        if (v->get_handler) {
            ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                               "duplicate variable name \"%V\"", &name);
            return NGX_CONF_ERROR;
        }

        v->get_handler = ngx_stream_lua_var_member;

        p = ngx_array_push(&mcf->prefixes);
        if (p == NULL) {
            return NGX_CONF_ERROR;
        }

        p->name = name;

        if (ngx_array_init(&p->indexes, cf->pool, 1, sizeof(ngx_uint_t))
            != NGX_OK)
        {
            return NGX_CONF_ERROR;
        }

        return NGX_CONF_OK;
    }

    v = ngx_stream_add_variable(cf, &name, NGX_STREAM_VAR_CHANGEABLE);
    if (v == NULL) {
        return NGX_CONF_ERROR;
    }

    if (v->get_handler || v->set_handler) {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                           "duplicate variable name \"%V\"", &name);
        return NGX_CONF_ERROR;
    }

    v->get_handler = ngx_stream_lua_var_not_found;

    index = ngx_stream_get_variable_index(cf, &name);
    if (index == NGX_ERROR) {
        return NGX_CONF_ERROR;
    }

    slot = ngx_array_push(&mcf->scalars);
    if (slot == NULL) {
        return NGX_CONF_ERROR;
    }

    *slot = v;

    return NGX_CONF_OK;
}


static char *
ngx_stream_lua_load_var_index(ngx_conf_t *cf, ngx_command_t *cmd, void *conf)
{
    ngx_str_t  *value;
    ngx_int_t   index;

    value = cf->args->elts;

    if (value[1].data[0] != '$') {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                           "invalid variable name \"%V\"", &value[1]);
        return NGX_CONF_ERROR;
    }

    value[1].len--;
    value[1].data++;

    index = ngx_stream_get_variable_index(cf, &value[1]);
    if (index == NGX_ERROR) {
        ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                           "unable to mark variable \"%V\" "
                           "as indexed: no memory",
                           &value[1]);
        return NGX_CONF_ERROR;
    }

    return NGX_CONF_OK;
}


static ngx_int_t
ngx_stream_lua_var_init(ngx_conf_t *cf)
{
    size_t                           len;
    ngx_uint_t                       i, j;
    ngx_lua_var_prefix_t            *prefix;
    ngx_stream_variable_t           *v, **scalars;
    ngx_stream_lua_var_main_conf_t  *mcf;
    ngx_stream_core_main_conf_t     *cmcf;

    mcf = ngx_stream_conf_get_module_main_conf(cf, ngx_stream_lua_var_module);
    cmcf = ngx_stream_conf_get_module_main_conf(cf, ngx_stream_core_module);
    scalars = mcf->scalars.elts;

    for (i = 0; i < mcf->scalars.nelts; i++) {
        if (scalars[i]->get_handler != ngx_stream_lua_var_not_found) {
            ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                               "duplicate variable name \"%V\"",
                               &scalars[i]->name);
            return NGX_ERROR;
        }
    }

    prefix = mcf->prefixes.elts;
    v = cmcf->prefix_variables.elts;

    for (i = 0; i < mcf->prefixes.nelts; i++) {
        for (j = 0; j < cmcf->prefix_variables.nelts; j++) {
            len = ngx_min(prefix[i].name.len, v[j].name.len);
            if (ngx_strncmp(prefix[i].name.data, v[j].name.data, len) == 0
                && (v[j].name.len != prefix[i].name.len
                    || v[j].get_handler != ngx_stream_lua_var_member))
            {
                ngx_conf_log_error(NGX_LOG_EMERG, cf, 0,
                                   "overlapping variable prefixes "
                                   "\"%V\" and \"%V\"",
                                   &prefix[i].name, &v[j].name);
                return NGX_ERROR;
            }
        }
    }

    return NGX_OK;
}


static ngx_int_t
ngx_stream_lua_var_init_module(ngx_cycle_t *cycle)
{
    ngx_uint_t                       i, *index;
    ngx_lua_var_prefix_t            *p;
    ngx_stream_variable_t           *v;
    ngx_stream_lua_var_main_conf_t  *mcf;
    ngx_stream_core_main_conf_t     *cmcf;

    mcf = ngx_stream_cycle_get_module_main_conf(cycle,
                                                ngx_stream_lua_var_module);
    if (mcf == NULL || mcf->prefixes.nelts == 0) {
        return NGX_OK;
    }

    cmcf = ngx_stream_cycle_get_module_main_conf(cycle, ngx_stream_core_module);
    v = cmcf->variables.elts;

    for (i = 0; i < cmcf->variables.nelts; i++) {
        if (v[i].get_handler != ngx_stream_lua_var_member) {
            continue;
        }

        p = ngx_lua_var_prefix(&mcf->prefixes, &v[i].name);
        if (p == NULL) {
            continue;
        }

        index = ngx_array_push(&p->indexes);
        if (index == NULL) {
            return NGX_ERROR;
        }

        *index = i;
    }

    return NGX_OK;
}


static ngx_lua_var_store_t *
ngx_stream_lua_var_store(ngx_stream_session_t *s, ngx_uint_t create)
{
    ngx_lua_var_store_t  *store;

    store = ngx_stream_get_module_ctx(s, ngx_stream_lua_var_module);
    if (store == NULL) {
        store = ngx_lua_var_store(s->connection->pool, s->variables, create);
        if (store) {
            ngx_stream_set_ctx(s, store, ngx_stream_lua_var_module);
        }
    }

    return store;
}


static ngx_int_t
ngx_stream_lua_var_member(ngx_stream_session_t *s,
    ngx_stream_variable_value_t *v, uintptr_t data)
{
    ngx_str_t  *name = (ngx_str_t *) data;

    ngx_str_t                        key;
    ngx_lua_var_prefix_t            *p;
    ngx_lua_var_store_t             *store;
    ngx_stream_lua_var_main_conf_t  *mcf;

    v->len = 0;
    v->data = NULL;
    v->valid = 0;
    v->not_found = 1;
    v->no_cacheable = 1;

    mcf = ngx_stream_get_module_main_conf(s, ngx_stream_lua_var_module);
    p = ngx_lua_var_prefix(&mcf->prefixes, name);
    if (p == NULL || name->len == p->name.len) {
        return NGX_OK;
    }

    key.data = name->data + p->name.len;
    key.len = name->len - p->name.len;

    store = ngx_stream_lua_var_store(s, 0);
    if (store) {
        (void) ngx_lua_var_lookup(store, p, &key, v);
    }

    return NGX_OK;
}


static ngx_lua_var_prefix_t *
ngx_stream_lua_var_find_prefix(ngx_stream_session_t *s, ngx_str_t *name,
    ngx_uint_t binding)
{
    ngx_str_t                        key;
    ngx_lua_var_prefix_t            *prefix;
    ngx_stream_lua_var_main_conf_t  *mcf;
    ngx_stream_core_main_conf_t     *cmcf;

    mcf = ngx_stream_get_module_main_conf(s, ngx_stream_lua_var_module);
    prefix = ngx_lua_var_prefix(&mcf->prefixes, name);
    if (prefix == NULL || binding) {
        return prefix;
    }

    cmcf = ngx_stream_get_module_main_conf(s, ngx_stream_core_module);
    key.len = name->len - prefix->name.len;
    key.data = name->data + prefix->name.len;

    if (ngx_lua_var_valid_name(&key) != NGX_OK
        || ngx_hash_find(&cmcf->variables_hash,
                         ngx_hash_key(name->data, name->len),
                         name->data, name->len))
    {
        return NULL;
    }

    return prefix;
}


static ngx_int_t
ngx_stream_lua_var_write(ngx_stream_session_t *s, ngx_str_t *name,
    ngx_keyval_t *fields, size_t n, ngx_uint_t replace, char **err)
{
    size_t                 i;
    ngx_str_t              key;
    ngx_uint_t            *indexes;
    ngx_lua_var_prefix_t  *p;
    ngx_lua_var_store_t   *store;

    p = ngx_stream_lua_var_find_prefix(s, name, replace);
    if (p == NULL) {
        return NGX_DECLINED;
    }

    key.len = name->len - p->name.len;
    key.data = name->data + p->name.len;

    if (replace && key.len != 0) {
        *err = "invalid variable prefix or suffix";
        return NGX_ERROR;
    }

    for (i = 0; i < n; i++) {
        if ((replace && ngx_lua_var_valid_name(&fields[i].key) != NGX_OK)
            || fields[i].value.len >= (1U << 28))
        {
            *err = "invalid variable field";
            return NGX_ERROR;
        }
    }

    store = ngx_stream_lua_var_store(s, 1);
    if (store == NULL) {
        *err = "no memory";
        return NGX_ERROR;
    }

    if (ngx_lua_var_publish(store, p, replace ? NULL : &key, fields, n, err)
        != NGX_OK)
    {
        return NGX_ERROR;
    }

    indexes = p->indexes.elts;

    for (i = 0; i < p->indexes.nelts; i++) {
        s->variables[indexes[i]].valid = 0;
        s->variables[indexes[i]].not_found = 0;
    }

    return NGX_OK;
}


static ngx_int_t
ngx_stream_lua_var_check_request(ngx_stream_lua_request_t *r, char **err)
{
    if (r == NULL) {
        *err = "no request object found";
        return NGX_ERROR;
    }

    if (r->session->connection->fd == (ngx_socket_t) -1) {
        *err = "API disabled in the current context";
        return NGX_ERROR;
    }

    if (r->session->variables == NULL) {
        *err = "request variables unavailable";
        return NGX_ERROR;
    }

    return NGX_OK;
}


int
ngx_stream_lua_ffi_var_publish(ngx_stream_lua_request_t *r, u_char *data,
    size_t len, ngx_keyval_t *fields, size_t n, int replace, char **err)
{
    ngx_str_t  name;

    if (ngx_stream_lua_var_check_request(r, err) != NGX_OK) {
        return NGX_ERROR;
    }

    name.data = data;
    name.len = len;

    return ngx_stream_lua_var_write(r->session, &name, fields, n, replace, err);
}


int
ngx_stream_lua_ffi_var_is_member(ngx_stream_lua_request_t *r, u_char *data,
    size_t len, char **err)
{
    ngx_str_t  name;

    if (ngx_stream_lua_var_check_request(r, err) != NGX_OK) {
        return NGX_ERROR;
    }

    name.data = data;
    name.len = len;

    if (ngx_stream_lua_var_find_prefix(r->session, &name, 0) == NULL) {
        return NGX_DECLINED;
    }

    return NGX_OK;
}


ngx_uint_t
ngx_stream_lua_ffi_var_load_indexes(ngx_str_t **names)
{
    ngx_uint_t                    i;
    ngx_stream_variable_t        *v;
    ngx_stream_core_main_conf_t  *cmcf;

    cmcf = ngx_stream_cycle_get_module_main_conf(ngx_cycle,
                                                 ngx_stream_core_module);

    if (names == NULL) {
        return cmcf->variables.nelts;
    }

    v = cmcf->variables.elts;

    ngx_stream_lua_var_assert(v != NULL);

    for (i = 0; i < cmcf->variables.nelts; i++) {
        ngx_stream_lua_var_assert(v[i].index == i);
        names[i] = &v[i].name;
    }

    return NGX_OK;
}


int
ngx_stream_lua_ffi_var_get_by_index(ngx_stream_lua_request_t *r,
    ngx_uint_t index, u_char **value, size_t *value_len, char **err)
{
    ngx_stream_session_t         *s;
    ngx_stream_variable_value_t  *vv;

    if (ngx_stream_lua_var_check_request(r, err) != NGX_OK) {
        return NGX_ERROR;
    }

    s = r->session;

    vv = ngx_stream_get_flushed_variable(s, index);
    if (vv == NULL || vv->not_found) {
        ngx_log_debug1(NGX_LOG_DEBUG_STREAM, s->connection->log, 0,
                       "variable value is not found by index %ui", index);

        return NGX_DECLINED;
    }

    *value = vv->data;
    *value_len = vv->len;

    ngx_log_debug2(NGX_LOG_DEBUG_STREAM, s->connection->log, 0,
                   "get variable value '%v' by index %ui", vv, index);

    return NGX_OK;
}


int
ngx_stream_lua_ffi_var_set_by_index(ngx_stream_lua_request_t *r,
    ngx_uint_t index, u_char *value, size_t value_len, char **err)
{
    u_char                       *p;
    ngx_stream_session_t         *s;
    ngx_stream_variable_t        *v, *exact;
    ngx_stream_variable_value_t  *vv;
    ngx_stream_core_main_conf_t  *cmcf;

    if (ngx_stream_lua_var_check_request(r, err) != NGX_OK) {
        return NGX_ERROR;
    }

    s = r->session;

    cmcf = ngx_stream_get_module_main_conf(s, ngx_stream_core_module);

    ngx_stream_lua_var_assert(index < cmcf->variables.nelts);

    v = cmcf->variables.elts;
    v = &v[index];

    if (v->get_handler == ngx_stream_lua_var_member) {
        return NGX_DECLINED;
    }

    /* The assignment logic is based on ngx_http_lua_variable.c. */

    if (!(v->flags & NGX_STREAM_VAR_CHANGEABLE)) {
        *err = "variable not changeable";
        return NGX_ERROR;
    }

    /* Indexed variables do not carry the original set handler. */

    if (v->get_handler != ngx_stream_lua_var_not_found
        && v->set_handler == NULL)
    {
        exact = ngx_hash_find(&cmcf->variables_hash,
                              ngx_hash_key(v->name.data, v->name.len),
                              v->name.data, v->name.len);
        if (exact && exact->set_handler) {
            v = exact;
        }
    }

    if (v->set_handler) {
        if (value != NULL && value_len) {
            vv = ngx_palloc(r->pool,
                            sizeof(ngx_stream_variable_value_t) + value_len);
            if (vv == NULL) {
                goto nomem;
            }

            p = (u_char *) (vv + 1);
            ngx_memcpy(p, value, value_len);
            value = p;

        } else {
            vv = ngx_palloc(r->pool, sizeof(ngx_stream_variable_value_t));
            if (vv == NULL) {
                goto nomem;
            }
        }

        if (value == NULL) {
            vv->valid = 0;
            vv->not_found = 1;
            vv->no_cacheable = 0;
            vv->data = NULL;
            vv->len = 0;

        } else {
            vv->valid = 1;
            vv->not_found = 0;
            vv->no_cacheable = 0;

            vv->data = value;
            vv->len = value_len;
        }

        v->set_handler(s, vv, v->data);

        return NGX_OK;
    }

    ngx_stream_lua_var_assert(v->flags & NGX_STREAM_VAR_INDEXED);

    vv = &s->variables[index];

    if (value == NULL) {
        vv->valid = 0;
        vv->not_found = 1;
        vv->no_cacheable = 0;

        vv->data = NULL;
        vv->len = 0;

    } else {
        p = ngx_palloc(r->pool, value_len);
        if (p == NULL) {
            goto nomem;
        }

        ngx_memcpy(p, value, value_len);
        value = p;

        vv->valid = 1;
        vv->not_found = 0;
        vv->no_cacheable = 0;

        vv->data = value;
        vv->len = value_len;
    }

    return NGX_OK;

nomem:

    *err = "no memory";
    return NGX_ERROR;
}
