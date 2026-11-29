# ngx_lua_var_module

Registers writable nginx variables and variable prefixes for Lua in HTTP and Stream. Indexed access is based on [lua-kong-nginx-module](https://github.com/Kong/lua-kong-nginx-module).

## Example

```nginx
http {
    lua_var $auth_remote_status;
    lua_var $auth_remote_header_;

    init_by_lua_block {
        require("resty.var").patch_metatable()
    }

    server {
        location / {
            access_by_lua_block {
                local var = require "resty.var"
                var.set("auth_remote_status", 200)
                var.bind("auth_remote_header_", { x_role = "reader" })
            }

            add_header X-Role $auth_remote_header_x_role;
            proxy_pass http://backend;
        }
    }
}
```

## Installation

Build nginx with `--add-module=/path/to/ngx_lua_var_module`. Install `lualib/resty/var.lua` under `resty/` on the Lua search path for each subsystem. The HTTP and Stream modules require their corresponding OpenResty Lua modules.

## Directives

### lua_var

**Syntax:** `lua_var $name;`\
**Default:** —\
**Context:** `http`, `stream`

Declares a writable variable. A name ending in `_` declares a prefix; concrete names such as `$auth_remote_header_x_role` can be used directly in nginx configuration without being declared individually. Names use lowercase ASCII letters, digits and underscores, and cannot start with a digit. Variable prefixes cannot overlap. An exact nginx variable takes precedence over a prefix.

### lua_load_var_index

**Syntax:** `lua_load_var_index $variable;`\
**Default:** —\
**Context:** `http`, `server`, `location`; `stream`, `server`

Indexes an existing variable for Lua access. The index applies throughout its subsystem. Variables declared by `lua_var` as individual variables are already indexed.

## Lua API

Require `resty.var` separately in each subsystem. Lua variable names omit the leading `$`. Call `load_indexes()` or `patch_metatable()` in `init_by_lua_block` to load the indices used by `var.get` and `var.set`.

| Call | Behavior |
| --- | --- |
| `var.patch_metatable()` | Call once in `init_by_lua_block`. Enables indexed access through `ngx.var`. Use `var.set` or `var.bind` to write prefix members. |
| `var.load_indexes()` | Loads and returns the name-to-index table in `init_by_lua_block`, without changing the `ngx.var` metatable. |
| `var.get(name)` | Reads an indexed variable or a member of a prefix declared by `lua_var`. Other names raise an error. An unset value returns `nil`; an empty string remains `""`. |
| `var.set(name, value)` | Writes a writable indexed variable or a member of a prefix declared by `lua_var`. Other names raise an error. Assign `nil` to unset a value. |
| `var.bind(prefix, fields)` | Replaces all members of the named prefix at once. Keys are suffixes made of lowercase ASCII letters, digits and underscores; values are binary-safe strings. An empty table clears the prefix. Invalid input raises an error and leaves the previous binding intact. |

`bind` copies the supplied bytes into nginx-owned storage; the caller can discard or modify the Lua table afterward. Nginx reads the stored values without calling Lua. For example, `ngx.var.auth_remote_header_x_role` reads the `x_role` member without `patch_metatable()` or `lua_load_var_index`. A replaced value already returned to nginx stays valid until the main HTTP request or Stream session ends.

HTTP bindings survive internal redirects. Subrequests sharing the parent's nginx variable array, including slice subrequests, share the binding. A subrequest with a separate variable array reads through to its parent until it writes a member or replaces the prefix. Its writes do not change the parent. Stream bindings are local to the current session.

## License

Copyright (C) Hanada.
Copyright 2020–2026 Kong Inc.
Licensed under the [Apache License, Version 2.0](LICENSE).
