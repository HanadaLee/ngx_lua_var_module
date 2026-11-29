--
-- @module resty.var

local ffi = require "ffi"
local base = require "resty.core.base"


local C = ffi.C
local ffi_new = ffi.new
local ffi_str = ffi.string
local ffi_cast = ffi.cast
local next = next
local var = ngx.var
local req = ngx.req
local type = type
local error = error
local assert = assert
local tostring = tostring
local tonumber = tonumber
local getmetatable = getmetatable
local orig_get_request = base.get_request
local get_size_ptr = base.get_size_ptr
local get_phase = ngx.get_phase
local subsystem = ngx.config.subsystem
local NGX_OK = ngx.OK
local NGX_ERROR = ngx.ERROR
local NGX_DECLINED = ngx.DECLINED


local variable_index = {}
local bypassed_indexes = {}
local metatable_patched
local str_replace_char
local replace_dashes_lower

local HTTP_PREFIX = "http_"

local ngx_lua_ffi_var_get_by_index
local ngx_lua_ffi_var_set_by_index
local ngx_lua_ffi_var_load_indexes
local is_member
local publish

ffi.cdef[[typedef struct { ngx_str_t key; ngx_str_t value; } ngx_lua_var_pair_t;]]


if subsystem == "http" then
    ffi.cdef[[
    int ngx_http_lua_ffi_var_get_by_index(ngx_http_request_t *r,
        unsigned int var_index, char **value, size_t *value_len, char **err);

    int ngx_http_lua_ffi_var_set_by_index(ngx_http_request_t *r,
        unsigned int index, const unsigned char *value, size_t value_len,
        char **err);

    unsigned int ngx_http_lua_ffi_var_load_indexes(ngx_str_t **names);
    int ngx_http_lua_ffi_var_is_member(ngx_http_request_t *r, const char *name,
        size_t len, char **err);
    int ngx_http_lua_ffi_var_publish(ngx_http_request_t *r, const char *name,
        size_t len, const ngx_lua_var_pair_t *fields, size_t n, int replace,
        char **err);
    ]]

    ngx_lua_ffi_var_get_by_index = C.ngx_http_lua_ffi_var_get_by_index
    ngx_lua_ffi_var_set_by_index = C.ngx_http_lua_ffi_var_set_by_index
    ngx_lua_ffi_var_load_indexes = C.ngx_http_lua_ffi_var_load_indexes
    is_member = C.ngx_http_lua_ffi_var_is_member
    publish = C.ngx_http_lua_ffi_var_publish

    str_replace_char = require("resty.core.utils").str_replace_char
    replace_dashes_lower = function(str)
        return str_replace_char(str:lower(), "-", "_")
    end

elseif subsystem == "stream" then
    ffi.cdef[[
    int ngx_stream_lua_ffi_var_get_by_index(ngx_stream_lua_request_t *r,
        unsigned int var_index, char **value, size_t *value_len, char **err);

    int ngx_stream_lua_ffi_var_set_by_index(ngx_stream_lua_request_t *r,
        unsigned int index, const unsigned char *value, size_t value_len,
        char **err);

    unsigned int ngx_stream_lua_ffi_var_load_indexes(ngx_str_t **names);
    int ngx_stream_lua_ffi_var_is_member(ngx_stream_lua_request_t *r, const char *name,
        size_t len, char **err);
    int ngx_stream_lua_ffi_var_publish(ngx_stream_lua_request_t *r, const char *name,
        size_t len, const ngx_lua_var_pair_t *fields, size_t n, int replace,
        char **err);
    ]]

    ngx_lua_ffi_var_get_by_index = C.ngx_stream_lua_ffi_var_get_by_index
    ngx_lua_ffi_var_set_by_index = C.ngx_stream_lua_ffi_var_set_by_index
    ngx_lua_ffi_var_load_indexes = C.ngx_stream_lua_ffi_var_load_indexes
    is_member = C.ngx_stream_lua_ffi_var_is_member
    publish = C.ngx_stream_lua_ffi_var_publish
end


local value_ptr = ffi_new("unsigned char *[1]")
local errmsg = base.get_errmsg_ptr()


local function get_request()
    local r = orig_get_request()

    if not r then
        error("no request found")
    end

    return r
end


local function load_indexes()
    if get_phase() ~= "init" then
        error("load_indexes can only be called in init phase")
    end

    local count = ngx_lua_ffi_var_load_indexes(nil)
    count = tonumber(count)

    local names_buf = ffi_new("ngx_str_t *[?]", count)

    local rc = ngx_lua_ffi_var_load_indexes(names_buf)

    if rc == NGX_OK then
        for i = 0, count - 1 do
            local name = ffi_str(names_buf[i].data, names_buf[i].len)
            variable_index[name] = i
        end
    end

    return variable_index
end


local function var_get_by_index(index)
    local r = get_request()

    local value_len = get_size_ptr()

    local rc = ngx_lua_ffi_var_get_by_index(r, index, value_ptr, value_len, errmsg)

    if rc == NGX_OK then
        local value = ffi_str(value_ptr[0], value_len[0])
        return value
    end

    if rc == NGX_DECLINED then
        return nil
    end

    assert(rc == NGX_ERROR)
    error(ffi_str(errmsg[0]), 2)
end


local function var_set_by_index(index, value)
    local r = get_request()

    local value_len
    if value == nil then
        value_len = 0

    else
        if type(value) ~= 'string' then
            value = tostring(value)
        end

        value_len = #value
    end

    local rc = ngx_lua_ffi_var_set_by_index(r, index, value, value_len, errmsg)

    if rc == NGX_OK or rc == NGX_DECLINED then
        return rc == NGX_OK
    end

    assert(rc == NGX_ERROR)
    error(ffi_str(errmsg[0]), 2)
end


local function bypass_index(name)
    local index = variable_index[name]
    if index then
        bypassed_indexes[name] = index
        variable_index[name] = nil
    end
end


local function patch_functions()
    local orig_set_uri_args = req.set_uri_args

    req.set_uri_args = function(...)
        bypass_index("args")

        return orig_set_uri_args(...)
    end

    local orig_set_header = req.set_header

    req.set_header = function(name, value)
        local normalized_header = replace_dashes_lower(name)
        normalized_header = HTTP_PREFIX .. normalized_header
        bypass_index(normalized_header)

        return orig_set_header(name, value)
    end
end


local function set_member(name, value)
    local pair = ffi_new("ngx_lua_var_pair_t[1]")
    if value ~= nil then
        value = tostring(value)
        pair[0].value.data = ffi_cast("unsigned char *", value)
        pair[0].value.len = #value
    end

    local rc = publish(get_request(), name, #name, pair, 1, 0, errmsg)
    if rc == NGX_ERROR then
        error(ffi_str(errmsg[0]), 2)
    end

    return rc == NGX_OK
end


local function bind(name, fields)
    if type(name) ~= "string" or type(fields) ~= "table" then
        error("expected a prefix name and a table of string fields", 2)
    end

    local items = {}
    local n = 0
    for k, v in next, fields do
        if type(k) ~= "string" or type(v) ~= "string" then
            error("variable field names and values must be strings", 2)
        end
        items[2 * n + 1] = k
        items[2 * n + 2] = v
        n = n + 1
    end

    local pairs = ffi_new("ngx_lua_var_pair_t[?]", n)
    for i = 0, n - 1 do
        local k, v = items[2 * i + 1], items[2 * i + 2]
        local pair = pairs[i]
        pair.key.data = ffi_cast("unsigned char *", k)
        pair.key.len = #k
        pair.value.data = ffi_cast("unsigned char *", v)
        pair.value.len = #v
    end

    local rc = publish(get_request(), name, #name, pairs, n, 1, errmsg)
    if rc == NGX_DECLINED then
        error("unknown variable prefix: " .. name, 2)
    elseif rc ~= NGX_OK then
        error(ffi_str(errmsg[0]), 2)
    end
end


local function patch_metatable()
    if get_phase() ~= "init" then
        error("patch_metatable can only be called in init phase")
    end

    if metatable_patched then
        error("patch_metatable should only be called once")
    end

    metatable_patched = true

    load_indexes()

    local mt = getmetatable(var)
    local orig_get = mt.__index
    local orig_set = mt.__newindex

    mt.__index = function(self, name)
        local index = variable_index[name]
        if index then
            return var_get_by_index(index)
        end

        return orig_get(self, name)
    end

    mt.__newindex = function(self, name, value)
        local index = variable_index[name]
        if index and var_set_by_index(index, value) then
            return
        end

        return orig_set(self, name, value)
    end

    if subsystem == "http" then
        patch_functions()
    end
end


local function set_by_name(name, value)
    local index = variable_index[name] or bypassed_indexes[name]
    if index and var_set_by_index(index, value) then
        return
    end

    if type(name) == "string" and set_member(name, value) then
        return
    end

    error("nginx variable is not indexed", 2)
end


local function get_by_name(name)
    local index = variable_index[name]
    if index then
        return var_get_by_index(index)
    end

    if bypassed_indexes[name] then
        return var[name]
    end

    if type(name) == "string" then
        local rc = is_member(get_request(), name, #name, errmsg)
        if rc == NGX_OK then
            return var[name]
        end

        if rc == NGX_ERROR then
            error(ffi_str(errmsg[0]), 2)
        end
    end

    error("nginx variable is not indexed", 2)
end


return {
    patch_metatable = patch_metatable,
    load_indexes = load_indexes,
    bind = bind,
    set = set_by_name,
    get = get_by_name,
}