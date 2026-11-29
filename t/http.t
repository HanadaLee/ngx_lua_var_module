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

use Test::Nginx::Socket::Lua;

repeat_each(1);
plan tests => repeat_each() * blocks() * 3;

no_long_string();
run_tests();

__DATA__

=== TEST 1: indexed variables are available through both APIs
--- http_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_load_var_index $http_x_test;
    lua_load_var_index $args;

    init_by_lua_block {
        require("resty.var").patch_metatable()
    }
--- config
    set $indexed original;
    lua_load_var_index $indexed;

    location = /t {
        content_by_lua_block {
            local var = require "resty.var"

            var.set("args", "foo=bar")
            assert(ngx.req.get_uri_args().foo == "bar")
            ngx.req.set_uri_args({ foo = "changed" })
            var.set("args", "foo=restored")
            assert(var.get("args") == "foo=restored")
            assert(ngx.req.get_uri_args().foo == "restored")
            ngx.say(ngx.var.http_x_test)
            ngx.say(var.get("http_x_test"))
            ngx.say(var.get("indexed"))

            var.set("indexed", "ffi")
            ngx.say(ngx.var.indexed)

            ngx.var.indexed = "metatable"
            ngx.say(var.get("indexed"))

            var.set("indexed", nil)
            ngx.say(var.get("indexed") == nil)
        }
    }
--- request
GET /t
--- more_headers
X-Test: header
--- response_body
header
header
original
ffi
metatable
true
--- no_error_log
[error]



=== TEST 2: request mutations invalidate indexed header values
--- http_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_load_var_index $http_x_test;

    init_by_lua_block {
        require("resty.var").patch_metatable()
    }
--- config
    location = /t {
        content_by_lua_block {
            ngx.say(ngx.var.http_x_test)
            ngx.req.set_header("X-Test", "changed")
            ngx.say(ngx.var.http_x_test)
        }
    }
--- request
GET /t
--- more_headers
X-Test: original
--- response_body
original
changed
--- no_error_log
[error]



=== TEST 3: phase, name, and mutability errors are reported
--- http_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_load_var_index $remote_addr;

    init_by_lua_block {
        require("resty.var").patch_metatable()
    }
--- config
    location = /t {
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
    }
--- request
GET /t
--- response_body
false
true
false
true
false
true
--- no_error_log
[error]



=== TEST: scalar assignment and atomic prefix publication
--- http_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_var $auth_status;
    lua_var $auth_header_;
    lua_load_var_index $auth_header_known;
    init_by_lua_block { require("resty.var").patch_metatable() }
--- config
    location = /t {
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
    }
--- request
GET /t
--- response_body
ok
--- no_error_log
[error]



=== TEST: redirect, isolated and shared subrequests use the correct binding
--- http_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_var $auth_status;
    lua_var $auth_header_;
    lua_load_var_index $auth_header_known;
    init_by_lua_block { require("resty.var").patch_metatable() }
--- config
    location = /t {
        content_by_lua_block {
            local var = require "resty.var"
            var.bind("auth_header_", { known = "parent", other = "outer" })
            local a = ngx.location.capture("/child")
            assert(a.body == "parent/child\n", a.body)
            assert(ngx.var.auth_header_known == "parent")
            local b = ngx.location.capture("/child", { share_all_vars = true })
            assert(b.body == "parent/child\n", b.body)
            assert(ngx.var.auth_header_known == "child")
            return ngx.exec("/done")
        }
    }
    location = /child {
        content_by_lua_block {
            local var = require "resty.var"
            local old = ngx.var.auth_header_known
            var.set("auth_header_known", "child")
            ngx.say(old, "/", ngx.var.auth_header_known)
        }
    }
    location = /done { return 200 "$auth_header_known/$auth_header_other"; }
--- request
GET /t
--- response_body chomp
child/outer
--- no_error_log
[error]


=== TEST: slice subrequests read the binding published before the redirect
--- http_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_var $auth_header_;
    init_by_lua_block { require("resty.var").patch_metatable() }
--- config
    location = /t {
        content_by_lua_block {
            require("resty.var").bind("auth_header_", { token = "slice-ok" })
            return ngx.exec("/sliced")
        }
    }
    location = /sliced {
        slice on;
        slice_size 4;
        proxy_set_header Range $slice_range;
        proxy_set_header X-Token $auth_header_token;
        proxy_pass http://127.0.0.1:$TEST_NGINX_SERVER_PORT/origin;
    }
    location = /origin {
        content_by_lua_block {
            assert(ngx.var.http_x_token == "slice-ok")
            local first, last = ngx.var.http_range:match("^bytes=(%d+)%-(%d+)$")
            first, last = tonumber(first), tonumber(last)
            assert(last == first + 3 and last < 12)
            ngx.status = 206
            ngx.header.content_range = "bytes " .. first .. "-" .. last .. "/12"
            ngx.header.content_length = 4
            ngx.print(("abcdefghijkl"):sub(first + 1, last + 1))
        }
    }
--- request
GET /t
--- response_body chomp
abcdefghijkl
--- no_error_log
[error]



=== TEST: native ngx.var reads prefix members without a metatable patch
--- http_config
    lua_package_path '$TEST_NGINX_MODULE_LUALIB/?.lua;$TEST_NGINX_RESTY_LUALIB/?.lua;;';
    lua_var $auth_header_;
    lua_var $auth_status;
    lua_var $limit_;
    init_by_lua_block {
        local indexes = require("resty.var").load_indexes()
        assert(indexes.auth_header_role == nil)
        assert(indexes.limit_rate == nil)
    }
--- config
    location = /t {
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
            local ok, err = pcall(var.get, "limit_rate")
            assert(not ok and err:find("not indexed", 1, true), err)
            ngx.var.limit_rate = "4k"
            assert(ngx.var.limit_rate == "4096")
            local ok, err = pcall(var.set, "limit_rate", "8k")
            assert(not ok and err:find("not indexed", 1, true), err)
            assert(ngx.var.limit_rate == "4096")
            ngx.say("ok")
        }
    }
--- request
GET /t
--- response_body
ok
--- no_error_log
[error]
