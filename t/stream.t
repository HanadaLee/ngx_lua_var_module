# vim:set ft= ts=4 sw=4 et:

use Cwd qw(abs_path);
use FindBin;

BEGIN {
    $ENV{TEST_NGINX_MODULE_LUALIB} =
        abs_path("$FindBin::Bin/../lualib");
    $ENV{TEST_NGINX_RESTY_LUALIB} ||= "/usr/local/openresty/lualib";
    $ENV{TEST_NGINX_INIT_BY_LUA} =
        "package.path = '$ENV{TEST_NGINX_RESTY_LUALIB}/?.lua;' "
        . ".. (package.path or ''); require 'resty.core'";
}

use Test::Nginx::Socket::Lua::Stream;

repeat_each(1);
plan tests => repeat_each() * blocks() * 3;

no_long_string();
run_tests();

__DATA__

=== TEST 1: stream indexed get and set
--- stream_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_load_var_index $remote_addr;

    init_by_lua_block {
        require("resty.var").patch_metatable()
    }
--- stream_server_config
    set $indexed original;
    lua_load_var_index $indexed;

    content_by_lua_block {
        local var = require "resty.var"

        ngx.say(var.get("remote_addr"))
        ngx.say(ngx.var.remote_addr)
        ngx.say(var.get("indexed"))
        var.set("indexed", "ffi")
        ngx.say(ngx.var.indexed)
        ngx.var.indexed = "metatable"
        ngx.say(var.get("indexed"))
        var.set("indexed", nil)
        ngx.say(var.get("indexed") == nil)
    }
--- stream_response
127.0.0.1
127.0.0.1
original
ffi
metatable
true
--- no_error_log
[error]



=== TEST 2: stream phase, name, and mutability errors
--- stream_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_load_var_index $remote_addr;

    init_by_lua_block {
        require("resty.var").patch_metatable()
    }
--- stream_server_config
    content_by_lua_block {
        local var = require "resty.var"
        local ok_phase, phase_err = pcall(var.load_indexes)
        local ok_name, name_err = pcall(var.get, "not_indexed")
        local ok_set, set_err = pcall(var.set, "remote_addr", "127.0.0.2")
        local ok_unknown, err = pcall(var.set, "not_indexed", "value")
        assert(not ok_unknown and err:find("not indexed", 1, true), err)

        ngx.say(ok_phase)
        ngx.say(phase_err:find("init phase", 1, true) ~= nil)
        ngx.say(ok_name)
        ngx.say(name_err:find("not indexed", 1, true) ~= nil)
        ngx.say(ok_set)
        ngx.say(set_err:find("not changeable", 1, true) ~= nil)
    }
--- stream_response
false
true
false
true
false
true
--- no_error_log
[error]



=== TEST: scalar assignment and atomic prefix publication
--- stream_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_var $auth_status;
    lua_var $auth_header_;
    lua_load_var_index $auth_header_known;
    init_by_lua_block { require("resty.var").patch_metatable() }
--- stream_server_config
    content_by_lua_block {
        local var = require "resty.var"
        assert(ngx.var.auth_status == nil)
        var.set("auth_status", 200)
        assert(ngx.var.auth_status == "200")
        ngx.var.auth_status = "204"
        assert(var.get("auth_status") == "204")
        var.set("auth_status", nil)
        assert(ngx.var.auth_status == nil)
        local fields = { known = "one", extra = "\0bin", vacant = "" }
        var.bind("auth_header_", fields)
        fields.known = "detached"
        assert(ngx.var.auth_header_known == "one")
        local function assign(name) ngx.var[name] = "native write" end
        assert(not pcall(assign, "auth_header_known"))
        assert(not pcall(assign, "auth_header_extra"))
        var.bind("auth_header_", { known = "one", extra = "\0bin", vacant = "" })
        assert(var.get("auth_header_known") == "one")
        assert(var.get("auth_header_extra") == "\0bin")
        assert(ngx.var.auth_header_vacant == "")
        var.set("auth_header_extra", "point")
        var.set("auth_header_known", 201)
        assert(ngx.var.auth_header_extra == "point")
        assert(ngx.var.auth_header_known == "201")
        assert(not pcall(var.bind, "auth_header_", { ["bad-key"] = "x" }))
        assert(not pcall(var.bind, "auth_header_", { valid = 1 }))
        assert(not pcall(var.bind, "unknown_prefix_", {}))
        assert(ngx.var.auth_header_known == "201")
        var.bind("auth_header_", { known = "two" })
        assert(ngx.var.auth_header_extra == nil)
        var.set("auth_header_known", nil)
        assert(ngx.var.auth_header_known == nil)
        var.set("auth_header_extra", "restored")
        assert(var.get("auth_header_extra") == "restored")
        var.bind("auth_header_", {})
        assert(ngx.var.auth_header_extra == nil)
        ngx.say("ok")
    }
--- stream_response
ok
--- no_error_log
[error]



=== TEST: native ngx.var reads prefix members without a metatable patch
--- stream_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_var $auth_header_;
    lua_var $auth_status;
    init_by_lua_block {
        local indexes = require("resty.var").load_indexes()
        assert(indexes.auth_header_role == nil)
    }
--- stream_server_config
    content_by_lua_block {
        local var = require "resty.var"
        assert(ngx.var.auth_header_role == nil)
        var.bind("auth_header_", { role = "reader", hidden = "" })
        assert(ngx.var.auth_header_role == "reader")
        assert(ngx.var["auth_header_" .. "hidden"] == "")
        var.set("auth_header_role", "admin")
        assert(ngx.var.auth_header_role == "admin")
        var.set("auth_status", 200)
        assert(ngx.var.auth_status == "200")
        var.set("auth_header_role", nil)
        assert(ngx.var.auth_header_role == nil)
        var.bind("auth_header_", {})
        assert(ngx.var.auth_header_hidden == nil)
        assert(not pcall(var.get, "auth_header_bad-key"))
        assert(not pcall(var.set, "auth_header_bad-key", "value"))
        local ok, err = pcall(var.set, "not_indexed", "x")
        assert(not ok and err:find("not indexed", 1, true), err)
        ngx.say("ok")
    }
--- stream_response
ok
--- no_error_log
[error]
