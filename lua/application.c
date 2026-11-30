#include "binding.h"

#define WORKER_START "on_worker_start"
#define WORKER_STOP "on_worker_stop"

struct application {
    struct rl_server *server;
    knurl_xml_config xml;
    int reference;
    int xml_input;
};

struct request_call {
    const struct application *app;
    const knurl_request_snapshot *request;
    knurl_reply *reply;
    knurl_source *source;
    struct rl_json *json;
    knurl_error *error;
    knurl_status status;
};

struct reader {
    knurl_source *source;
};

knurl_status rl_lua_failure(lua_State *L, int result, const char *operation,
                            knurl_error *error)
{
    const char *message = lua_type(L, -1) == LUA_TSTRING
                              ? lua_tostring(L, -1)
                              : "Lua callback failed";
    knurl_status status = result == LUA_ERRMEM ? KNURL_NOMEM : KNURL_STATE;
    if (error != NULL) {
        rl_fail(error, status, message);
        snprintf(error->operation, sizeof(error->operation), "%s", operation);
    }
    return status;
}

static int worker_hook(lua_State *L)
{
    const char *name = lua_touserdata(L, 2);
    rl_field(L, 1, name);
    if (!lua_isnil(L, -1))
        lua_call(L, 0, 0);
    return 0;
}

static knurl_status worker_callback(struct rl_server *server, const char *name,
                                    knurl_error *error)
{
    lua_State *L = server->worker;
    int result;
    knurl_status status = KNURL_OK;
    if (!lua_checkstack(L, 3))
        return rl_fail(error, KNURL_NOMEM, "reserving worker callback stack");
    lua_pushcfunction(L, worker_hook);
    lua_pushvalue(L, 1);
    lua_pushlightuserdata(L, (void *)name);
    result = lua_pcall(L, 2, 0, 0);
    if (result != LUA_OK)
        status = rl_lua_failure(L, result, name, error);
    lua_settop(L, 1);
    return status;
}

static knurl_status start(void *data, knurl_error *error)
{
    return worker_callback(data, WORKER_START, error);
}

static knurl_status stop(void *data, knurl_error *error)
{
    struct rl_server *server = data;
    knurl_status status;
    rl_cleanup_drain(server, 0);
    status = worker_callback(server, WORKER_STOP, error);
    rl_cleanup_drain(server, 1);
    return status;
}

knurl_status rl_server_run(lua_State *L, struct rl_server *server,
                           knurl_error *error)
{
    knurl_status status;
    if (server->has_lua) {
        lua_getiuservalue(L, 1, 1);
        server->worker = lua_newthread(L);
        /* The blocked parent's call frame roots this coroutine and its
         * callback table. Each fork exclusively executes it on its pool thread.
         */
        lua_pushvalue(L, -2);
        lua_xmove(L, server->worker, 1);
        server->pool.on_thread_start = start;
        server->pool.on_thread_stop = stop;
        server->pool.userdata = server;
        status = knurl_server_set_blocking_pool(server->native, &server->pool,
                                                error);
        if (status != KNURL_OK) {
            server->worker = NULL;
            return status;
        }
    }
    server->running = 1;
    status = knurl_server_run(server->native, NULL, error);
    server->running = 0;
    server->worker = NULL;
    return status;
}

static int read_body(lua_State *L)
{
    struct reader *reader = lua_touserdata(L, lua_upvalueindex(1));
    size_t capacity = 16384, length = 0;
    luaL_Buffer buffer;
    void *bytes;
    knurl_status status;
    knurl_error error;
    if (reader->source == NULL)
        return rl_result(L, rl_fail(&error, KNURL_STATE, "request has ended"),
                         &error);
    if ((!lua_isnoneornil(L, 2) && !rl_size(L, 2, &capacity)) ||
        capacity == 0 || capacity > 65536UL)
        return rl_result(
            L, rl_fail(&error, KNURL_INVALID, "read size must be in 1..65536"),
            &error);
    bytes = luaL_buffinitsize(L, &buffer, capacity);
    status =
        knurl_source_read(reader->source, bytes, capacity, &length, &error);
    luaL_pushresultsize(&buffer, status == KNURL_OK ? length : 0);
    if (status == KNURL_OK)
        return 1;
    if (status == KNURL_EOF) {
        lua_pushnil(L);
        return 1;
    }
    return rl_result(L, status, &error);
}

static int cancelled(lua_State *L)
{
    struct reader *reader = lua_touserdata(L, lua_upvalueindex(1));
    lua_pushboolean(L, reader->source == NULL ||
                           knurl_source_cancelled(reader->source));
    return 1;
}

static int new_reader(lua_State *L)
{
    struct reader *reader = lua_newuserdatauv(L, sizeof(*reader), 0);
    reader->source = NULL;
    return 1;
}

static void field_bytes(lua_State *L, const char *field, knurl_bytes bytes)
{
    lua_pushlstring(L, bytes.data, bytes.length);
    lua_setfield(L, -2, field);
}

void rl_push_request(lua_State *L, const knurl_request_snapshot *request,
                     int reader_index)
{
    size_t i;
    const knurl_auth_identity *identity = knurl_request_snapshot_auth(request);
    lua_createtable(L, 0, 8);
    field_bytes(L, "method", request->method_token);
    field_bytes(L, "path", request->path);
    field_bytes(L, "raw_path", request->raw_path);
    field_bytes(L, "query", request->query);
    if (identity != NULL) {
        lua_createtable(L, 0, 3);
        lua_pushstring(L, identity->subject);
        lua_setfield(L, -2, "subject");
        if (identity->users_id[0] != 0) {
            lua_pushstring(L, identity->users_id);
            lua_setfield(L, -2, "users_id");
        }
        if (identity->method == KNURL_AUTH_BEARER)
            lua_pushliteral(L, "bearer");
        else
            lua_pushstring(L, identity->method == KNURL_AUTH_MACHINE
                                  ? "machine"
                                  : "session");
        lua_setfield(L, -2, "method");
        lua_setfield(L, -2, "auth");
    }
    lua_createtable(L, 0, (int)request->param_count);
    for (i = 0; i < request->param_count; ++i) {
        const knurl_header *pair = &request->params[i];
        lua_pushlstring(L, pair->name.data, pair->name.length);
        lua_pushlstring(L, pair->value.data, pair->value.length);
        lua_rawset(L, -3);
    }
    lua_setfield(L, -2, "params");
    lua_createtable(L, (int)request->header_count, 0);
    for (i = 0; i < request->header_count; ++i) {
        lua_createtable(L, 0, 2);
        field_bytes(L, "name", request->headers[i].name);
        field_bytes(L, "value", request->headers[i].value);
        lua_rawseti(L, -2, (lua_Integer)i + 1);
    }
    lua_setfield(L, -2, "headers");
    if (reader_index != 0) {
        lua_pushvalue(L, reader_index);
        lua_pushcclosure(L, read_body, 1);
        lua_setfield(L, -2, "read");
        lua_pushvalue(L, reader_index);
        lua_pushcclosure(L, cancelled, 1);
        lua_setfield(L, -2, "cancelled");
    }
}

static knurl_status response_headers(lua_State *L, knurl_reply *reply,
                                     knurl_error *error)
{
    int table;
    const char *name, *value;
    size_t name_size, value_size;
    knurl_status status;
    rl_field(L, -1, "headers");
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        return KNURL_OK;
    }
    if (!lua_istable(L, -1))
        return rl_fail(error, KNURL_STATE, "response headers must be a table");
    table = lua_absindex(L, -1);
    lua_pushnil(L);
    while (lua_next(L, table)) {
        if (lua_type(L, -2) != LUA_TSTRING || lua_type(L, -1) != LUA_TSTRING)
            return rl_fail(error, KNURL_STATE,
                           "response headers must be strings");
        name = lua_tolstring(L, -2, &name_size);
        value = lua_tolstring(L, -1, &value_size);
        if (memchr(name, 0, name_size) || memchr(value, 0, value_size))
            return rl_fail(error, KNURL_STATE, "response headers contain NUL");
        status = knurl_reply_header_add(reply, name, value, error);
        if (status != KNURL_OK)
            return status;
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    return KNURL_OK;
}

static knurl_status stage_response(lua_State *L, struct request_call *call)
{
    static const char *const fields[] = {"status",  "body", "content_type",
                                         "headers", "json", "stream",
                                         "sse",     "xml"};
    const char *type = NULL;
    size_t status_code = 200;
    knurl_status status;
    knurl_bytes bytes;
    int response, body, json, stream, sse, xml, selected;
    if (lua_isnil(L, -1))
        return knurl_reply_status(call->reply, 204, call->error);
    if (lua_type(L, -1) == LUA_TSTRING) {
        bytes.data = lua_tolstring(L, -1, &bytes.length);
        return knurl_reply_bytes(call->reply, 200, "text/plain; charset=utf-8",
                                 bytes, call->error);
    }
    response = lua_absindex(L, -1);
    if (!rl_fields(L, response, fields, RL_COUNT(fields), call->error))
        return call->error->status;
    if (!rl_field_size(L, response, "status", &status_code) ||
        status_code < 200 || status_code > 599 ||
        !rl_field_string(L, response, "content_type", &type))
        return rl_fail(call->error, KNURL_STATE, "invalid Lua response fields");
    status = response_headers(L, call->reply, call->error);
    if (status != KNURL_OK)
        return status;

    rl_field(L, response, "body");
    body = lua_absindex(L, -1);
    rl_field(L, response, "json");
    json = lua_absindex(L, -1);
    rl_field(L, response, "stream");
    stream = lua_absindex(L, -1);
    rl_field(L, response, "sse");
    sse = lua_absindex(L, -1);
    rl_field(L, response, "xml");
    xml = lua_absindex(L, -1);
    selected = !lua_isnil(L, body) + !lua_isnil(L, json) +
               !lua_isnil(L, stream) + !lua_isnil(L, sse) + !lua_isnil(L, xml);
    if (selected > 1)
        return rl_fail(call->error, KNURL_INVALID,
                       "choose one of body, json, xml, stream or sse");
    if (!lua_isnil(L, xml))
        return rl_xml_reply(L, xml, call->reply, (int)status_code, type,
                            call->error);
    if (!lua_isnil(L, sse) || !lua_isnil(L, stream))
        return rl_stream_reply(L, lua_isnil(L, sse) ? stream : sse,
                               call->app->server, call->reply, (int)status_code,
                               type, !lua_isnil(L, sse), call->error);
    if (!lua_isnil(L, json)) {
        if (rl_json_record_reply(L, json, call->reply, (int)status_code, type,
                                 &status, call->error))
            return status;
        return rl_json_reply(L, json, call->reply, (int)status_code, type,
                             &call->json, call->error);
    }
    if (lua_isnil(L, body))
        return knurl_reply_status(call->reply, (int)status_code, call->error);
    if (lua_type(L, body) != LUA_TSTRING)
        return rl_fail(call->error, KNURL_STATE, "response body must be bytes");
    bytes.data = lua_tolstring(L, body, &bytes.length);
    return knurl_reply_bytes(call->reply, (int)status_code,
                             type != NULL ? type : "text/plain; charset=utf-8",
                             bytes, call->error);
}

static int invoke_handler(lua_State *L)
{
    struct request_call *call = lua_touserdata(L, 1);
    int decorations, input;
    lua_rawgeti(L, 3, call->app->reference);
    lua_getiuservalue(L, -1, 1);
    decorations = lua_absindex(L, -1);
    rl_field(L, decorations, "handler");
    rl_push_request(L, call->request, 2);
    input = lua_absindex(L, -1);
    rl_field(L, decorations, "schema");
    if (!lua_isnil(L, -1)) {
        call->status =
            rl_typed_input(L, -1, call->app->xml_input, &call->app->xml,
                           call->source, call->error);
        if (call->status != KNURL_OK) {
            if (call->status == KNURL_INVALID || call->status == KNURL_LIMIT ||
                call->status == KNURL_OVERFLOW) {
                knurl_error cause = *call->error;
                call->status = knurl_reply_error_json(
                    call->reply, 400, "request_decode", &cause, call->error);
            }
            return 0;
        }
        lua_setfield(L, input, "input");
    }
    lua_pop(L, 1);
    lua_call(L, 1, 1);
    call->status = stage_response(L, call);
    return 0;
}

static int handler_traceback(lua_State *L)
{
    luaL_traceback(L, L, NULL, 1);
    lua_createtable(L, 2, 0);
    lua_pushvalue(L, 1);
    lua_rawseti(L, -2, 1);
    lua_pushvalue(L, 2);
    lua_rawseti(L, -2, 2);
    return 1;
}

static knurl_status application_handler(const knurl_request_snapshot *request,
                                        knurl_source *source,
                                        knurl_reply *reply, void *data,
                                        knurl_error *error)
{
    const struct application *app = data;
    lua_State *L = app->server->worker;
    struct request_call call;
    struct reader *reader;
    int result;

    rl_cleanup_drain(app->server, 0);
    if (!lua_checkstack(L, 6))
        return rl_fail(error, KNURL_NOMEM,
                       "reserving application callback stack");
    lua_pushcfunction(L, new_reader);
    result = lua_pcall(L, 0, 1, 0);
    if (result != LUA_OK) {
        knurl_status status = rl_lua_failure(L, result, "lua_handler", error);
        lua_settop(L, 1);
        return status;
    }

    memset(&call, 0, sizeof(call));
    call.app = app;
    call.request = request;
    call.reply = reply;
    call.source = source;
    call.error = error;
    /* Anchor the reader below the protected call so it survives error unwind.
     */
    reader = lua_touserdata(L, 2);
    reader->source = source;
    lua_pushcfunction(L, handler_traceback);
    lua_pushcfunction(L, invoke_handler);
    lua_pushlightuserdata(L, &call);
    lua_pushvalue(L, 2);
    lua_pushvalue(L, 1);
    result = lua_pcall(L, 3, 0, 3);
    reader->source = NULL;
    rl_json_free(call.json);
    if (result == LUA_ERRRUN && lua_istable(L, -1)) {
        lua_rawgeti(L, -1, 1);
        call.status = rl_lua_failure(L, result, "lua_handler", error);
        if (error != NULL) {
            lua_pop(L, 1);
            lua_rawgeti(L, -1, 2);
            snprintf(error->detail, sizeof(error->detail), "%s",
                     lua_tostring(L, -1));
        }
    } else if (result != LUA_OK)
        call.status = rl_lua_failure(L, result, "lua_handler", error);
    lua_settop(L, 1);
    rl_cleanup_drain(app->server, 0);
    return call.status;
}

static int register_application(lua_State *L)
{
    static const char *const fields[] = {
        "path",         "path_kind",    "method",      "methods",
        "acl",          "auth",         "handler",     "max_body_bytes",
        "buffer_bytes", "request_json", "request_xml", "hooks"};
    static const char *const xml_strings[] = {"root_element", "text_key",
                                              "attribute_prefix"};
    struct rl_server *server = luaL_testudata(L, 1, RL_SERVER);
    struct rl_group *group = luaL_testudata(L, 1, RL_GROUP);
    struct application *app;
    struct rl_route *handle;
    knurl_auth *auth;
    knurl_route_config path;
    knurl_blocking_route_config route;
    knurl_async_route_hooks hooks;
    knurl_error error;
    knurl_status status;
    size_t i;
    int callback, owner = 1, callbacks, result, json, xml, options;

    if (group != NULL) {
        server = group->server;
        owner = lua_gettop(L) + 1;
        lua_getiuservalue(L, 1, 1);
    }
    if (server == NULL || server->native == NULL || server->running)
        return rl_result(
            L,
            rl_fail(&error, KNURL_STATE,
                    "application routes require an inactive server"),
            &error);
    if (!rl_fields(L, 2, fields, RL_COUNT(fields), &error))
        return rl_error(L, &error);
    knurl_route_config_init(&path);
    knurl_blocking_route_config_init(&route);
    if (!rl_route_path(L, 2, &path) ||
        !rl_methods(L, 2, KNURL_HTTP_METHODS_GET, &route.methods) ||
        !rl_field_size(L, 2, "buffer_bytes", &route.buffer_bytes))
        return rl_result(
            L,
            rl_fail(&error, KNURL_INVALID, "invalid application route fields"),
            &error);
    if (!rl_body_limit(L, 2, server, &route.body.max_bytes, &error) ||
        !rl_acl_option(L, 2, &route.acl, &error) ||
        !rl_auth_option(L, 2, &auth, &error))
        return rl_error(L, &error);
    route.path = path.path;
    route.path_kind = path.path_kind;
    rl_field(L, 2, "handler");
    if (!lua_isfunction(L, -1))
        return rl_result(
            L,
            rl_fail(&error, KNURL_INVALID,
                    "application route requires a handler function"),
            &error);
    callback = lua_absindex(L, -1);
    rl_field(L, 2, "request_json");
    json = lua_absindex(L, -1);
    rl_field(L, 2, "request_xml");
    xml = lua_absindex(L, -1);
    handle = rl_route_new(L, server);
    result = lua_gettop(L);
    lua_getiuservalue(L, owner, 1);
    callbacks = lua_absindex(L, -1);
    app = lua_newuserdatauv(L, sizeof(*app), 1);
    memset(app, 0, sizeof(*app));
    app->server = server;
    if (!rl_typed_options(L, json, xml, &app->xml, &error))
        return rl_error(L, &error);
    app->xml_input = !lua_isnil(L, xml);
    lua_createtable(L, 0, 5);
    options = lua_absindex(L, -1);
    lua_pushvalue(L, callback);
    lua_setfield(L, options, "handler");
    if (app->xml_input) {
        for (i = 0; i < RL_COUNT(xml_strings); ++i) {
            rl_field(L, xml, xml_strings[i]);
            lua_setfield(L, options, xml_strings[i]);
        }
        rl_field(L, xml, "schema");
    } else
        lua_pushvalue(L, json);
    lua_setfield(L, options, "schema");
    lua_setiuservalue(L, -2, 1);
    if (!rl_hooks_prepare(L, server, &hooks, &error))
        return rl_error(L, &error);
    app->reference = luaL_ref(L, callbacks);
    route.handler = application_handler;
    route.userdata = app;
    status =
        group != NULL
            ? knurl_route_group_blocking_route(group->native, &route,
                                               &handle->native, &error)
            : knurl_router_blocking_route(knurl_server_router(server->native),
                                          &route, &handle->native, &error);
    if (status != KNURL_OK) {
        rl_hooks_finish(L, &hooks, status);
        luaL_unref(L, callbacks, app->reference);
        return rl_error(L, &error);
    }
    if (auth != NULL)
        status = knurl_route_set_auth(handle->native, auth, &error);
    if (status == KNURL_OK && hooks.userdata != NULL)
        status = knurl_route_set_async_hooks(handle->native, &hooks, &error);
    rl_hooks_finish(L, &hooks, status);
    if (status != KNURL_OK)
        return rl_error(L, &error);
    server->has_lua = 1;
    lua_pushvalue(L, result);
    return 1;
}

static int register_worker_hook(lua_State *L)
{
    struct rl_server *server = luaL_testudata(L, 1, RL_SERVER);
    knurl_error error;
    if (server == NULL || server->native == NULL || server->running)
        return rl_result(L,
                         rl_fail(&error, KNURL_STATE,
                                 "worker hooks require an inactive server"),
                         &error);
    if (!lua_isfunction(L, 2))
        return rl_result(
            L, rl_fail(&error, KNURL_INVALID, "worker hook must be a function"),
            &error);
    lua_getiuservalue(L, 1, 1);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_pushvalue(L, 2);
    lua_rawset(L, -3);
    server->has_lua = 1;
    return rl_result(L, KNURL_OK, NULL);
}

void rl_application_open(lua_State *L, int group)
{
    lua_pushcfunction(L, register_application);
    lua_setfield(L, -2, "route");
    if (!group) {
        lua_pushliteral(L, WORKER_START);
        lua_pushcclosure(L, register_worker_hook, 1);
        lua_setfield(L, -2, WORKER_START);
        lua_pushliteral(L, WORKER_STOP);
        lua_pushcclosure(L, register_worker_hook, 1);
        lua_setfield(L, -2, WORKER_STOP);
    }
}
