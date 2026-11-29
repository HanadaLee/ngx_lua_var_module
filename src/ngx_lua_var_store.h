
/*
 * Copyright (C) Hanada
 */


#ifndef _NGX_LUA_VAR_STORE_H_INCLUDED_
#define _NGX_LUA_VAR_STORE_H_INCLUDED_


#include <ngx_config.h>
#include <ngx_core.h>


typedef struct {
    ngx_str_t    name;
    ngx_array_t  indexes;
} ngx_lua_var_prefix_t;


typedef struct ngx_lua_var_store_s  ngx_lua_var_store_t;


ngx_int_t ngx_lua_var_valid_name(ngx_str_t *name);
ngx_lua_var_prefix_t *ngx_lua_var_prefix(ngx_array_t *prefixes,
    ngx_str_t *name);
ngx_lua_var_store_t *ngx_lua_var_store(ngx_pool_t *pool, void *owner,
    ngx_uint_t create);
ngx_int_t ngx_lua_var_lookup(ngx_lua_var_store_t *store,
    ngx_lua_var_prefix_t *prefix, ngx_str_t *key, ngx_variable_value_t *v);
ngx_int_t ngx_lua_var_publish(ngx_lua_var_store_t *store,
    ngx_lua_var_prefix_t *prefix, ngx_str_t *key, ngx_keyval_t *fields,
    size_t n, char **err);


#endif /* _NGX_LUA_VAR_STORE_H_INCLUDED_ */
