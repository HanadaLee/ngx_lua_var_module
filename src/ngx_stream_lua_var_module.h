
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


#ifndef _NGX_STREAM_LUA_VAR_MODULE_H_INCLUDED_
#define _NGX_STREAM_LUA_VAR_MODULE_H_INCLUDED_


#include <ngx_config.h>
#include <ngx_core.h>
#include <ngx_stream.h>
#include "ngx_stream_lua_request.h"


#ifdef NGX_LUA_USE_ASSERT
#include <assert.h>
#define ngx_stream_lua_var_assert(a)  assert(a)
#else
#define ngx_stream_lua_var_assert(a)
#endif


int ngx_stream_lua_ffi_var_publish(ngx_stream_lua_request_t *r, u_char *data,
    size_t len, ngx_keyval_t *fields, size_t n, int replace, char **err);
int ngx_stream_lua_ffi_var_is_member(ngx_stream_lua_request_t *r, u_char *data,
    size_t len, char **err);
ngx_uint_t ngx_stream_lua_ffi_var_load_indexes(ngx_str_t **names);
int ngx_stream_lua_ffi_var_get_by_index(ngx_stream_lua_request_t *r,
    ngx_uint_t index, u_char **value, size_t *value_len, char **err);
int ngx_stream_lua_ffi_var_set_by_index(ngx_stream_lua_request_t *r,
    ngx_uint_t index, u_char *value, size_t value_len, char **err);


#endif /* _NGX_STREAM_LUA_VAR_MODULE_H_INCLUDED_ */
