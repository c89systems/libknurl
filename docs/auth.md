# Native route authentication

Knurl can protect a native route or a Lua application route with the same auth
policy. The route ACL runs first. Auth runs on a bounded native pool while the
Kore event loop continues serving other requests. Knurl waits for auth before
it opens route resources, grants `100 Continue`, or admits the body. Protected
routes and the login endpoints require HTTPS.

## C receiver methods

`knurl_auth_new()` returns a policy with a `close` method.
`knurl_auth_json_open()` returns a store with
`admin`, `issue`, `revoke`, `issue_bearer`, `revoke_bearer`,
`enroll_totp`, `prune` and `close` methods.
`knurl_oauth2_client_new()` returns a client with `token` and `close`
methods. Token acquisition can block on HTTPS and belongs on an application
worker or an administrative thread.

Routes, groups, native auth endpoints, and in-flight auth jobs hold their own
policy references. A policy retains the JSON store supplied in its configuration.
Close releases one owned reference, and distinct owners can release their
references concurrently. The final release destroys the policy or store handle.
Configure route and group attachments while the router is inactive.

Native endpoints registered with `knurl_auth_route()` stage their replies so
after-hooks installed with `knurl_route_set_async_hooks()` can inspect and edit
the response headers before they are sent.

The methods use the same ownership and error contracts as the free functions
in `<knurl/auth.h>`. For example, prune an existing store with either call
form on the same handle.

```c
static knurl_status prune_store(const char *path, knurl_error *error)
{
    knurl_auth_json *store;
    knurl_status status = knurl_auth_json_open(path, &store, error);
    if (status == KNURL_OK) {
        status = store->prune(store, error);
        knurl_auth_json_close(store);
    }
    return status;
}
```

## Browser sessions

Create a private state directory under the operating-system account that runs
Knurl. The password command reads a password of at least 15 bytes from standard
input and hides interactive input. The TOTP command generates and encrypts the
seed, then prints the enrollment URI once for the user's authenticator. Use
`--rotate` to replace an existing enrollment.

```sh
knurl -a auth -i
knurl -a auth -P -u alice
knurl -a auth -t -u alice
```

The auth action takes flags. Its default store is `./auth-state`. Supply
`-s, --store=DIRECTORY` to select another directory. Supplying just a store
option initializes it. See the [authentication CLI reference](knurl.md#authentication-cli)
for operation flags, short forms, and defaults.

```lua
local knurl = require('knurl')
local server <close> = assert(knurl.server{
  port = 8443,
  tls = {host = 'localhost', certificate = 'cert.pem', private_key = 'key.pem'},
})

local account <close> = assert(knurl.auth{
  name = 'account',
  store = './auth-state',
  login = 'totp',
})

assert(server:login{path = '/login', auth = account})
assert(server:logout{path = '/logout', auth = account})
assert(server:static_directory{path = '/private', root_dir = './private', auth = account})
assert(server:route{
  path = '/account/:page',
  auth = account,
  handler = function(req)
    return {json = {user = req.auth.subject, page = req.params.page}}
  end,
})
assert(server:run())
```

The browser submits `POST /login` as `application/x-www-form-urlencoded`
with `username`, `password` and `code`. Choose `login = 'password'` for a
password-only policy, which takes `username` and `password`. On success, the
endpoint returns HTTP 204 and sets a Secure, HttpOnly, SameSite=Strict cookie.
Forms can stay on the application's HTTPS origin, then navigate to a protected
page after success. A same-origin `POST /logout` revokes the session and clears
its cookie. The default lifetime is eight hours and `session_seconds` overrides
it. Use distinct names for different policies.

To let users enroll themselves, register `server:totp_enroll` with a
bootstrap session policy. That policy can use password or email-code login.
Keep the TOTP-required policy on the protected application routes.

```lua
local bootstrap <close> = assert(knurl.auth{
  name = 'bootstrap', store = './auth-state', login = 'password',
})
assert(server:login{path = '/enroll/login', auth = bootstrap})
assert(server:totp_enroll{path = '/enroll/totp', auth = bootstrap})
```

The TOTP login returns HTTP 428 after password verification if the account
needs enrollment. First sign in under the bootstrap policy, then POST an
empty form to `/enroll/totp` with its cookie. The endpoint returns HTTP 202
with a JSON `uri` for the authenticator. POST `confirm=<new code>` with
the same cookie within ten minutes to activate the seed and receive HTTP
204. If the provisioning response was lost, repeat the first POST to stage
a fresh seed. Use `application/x-www-form-urlencoded` on the same HTTPS
origin.

To rotate, submit `code=<current unused code>` instead of an empty form.
The current seed remains active until you confirm the replacement. Successful
confirmation invalidates existing sessions tied to the account's revision.
The JSON store also applies this to sessions issued after directory-backed
password or email verification.
Sign in on the TOTP-required route with a fresh code after confirmation.
The operator CLI can replace an enrollment directly.

An application receives `req.auth.subject` and `req.auth.method`. The method
is `session`, `machine` or `bearer`. C handlers use `knurl_request_auth()` or
`knurl_request_snapshot_auth()` from a native reader callback. Lua can also
assign a default policy with `server:group{prefix = '/private', auth = account}`.
`route:set_auth(policy)` or `group:set_auth(policy)` replaces an attachment
before the server runs. An explicit route policy takes precedence over its group.

## Email login

Set the delivery address with `knurl -a auth -u alice -e alice@example.com`.
Use `login = 'email'` and provide `smtp` in the policy.

```lua
local email <close> = assert(knurl.auth{
  name = 'email',
  store = './auth-state',
  login = 'email',
  smtp = {
    url = 'smtps://mail.example.com:465',
    from = 'login@example.com',
    username = 'login@example.com',
    password = assert(os.getenv('SMTP_PASSWORD')),
  },
})
assert(server:email_code{path = '/email/code', auth = email})
assert(server:login{path = '/email/login', auth = email})
assert(server:logout{path = '/email/logout', auth = email})
```

`POST /email/code` takes a form with `username`. It returns HTTP 202 once
queued. The response is the same whether or not the account has a delivery
address. Submit `username` and `code` to `POST /email/login` to redeem it.
A code expires after ten minutes and succeeds once. SMTP requires verified TLS.
Use `smtp://` for mandatory STARTTLS or `smtps://` for implicit TLS. The
optional `ca_file` overrides the system trust bundle and `timeout_ms` sets a
timeout up to ten seconds. SMTP delivery errors go to the configured Knurl
diagnostic logger. Delivery uses a separate native pool from password and
session verification. A successful send starts the resend cooldown. A failed
send releases its reservation and leaves any previously issued code usable.

## Ordered factors and machine credential issuance

```lua
local clients <close> = assert(knurl.auth{
  name = 'deployment', store = './auth-state', method = 'machine',
  steps = {'password', 'totp'},
})
assert(server:auth_workflow{path = '/provision', auth = clients})
assert(server:text{path = '/integration/health', auth = clients, body = 'ready'})
```

Select an ordered subset of `email_code`, `password` and `totp`. TOTP
requires a preceding factor. Configure SMTP when using `email_code`.
POST an HTTPS form to the workflow route with `username` and, if password
comes first, `password`. An email-first workflow sends a code to the
account's enrolled address and returns the same HTTP 202 shape for unknown
accounts.

Each HTTP 202 includes an opaque `workflow`, the current `step` and its
`required` field. POST back to the same path with that workflow and the
requested `password` or six-digit `code`. The workflow expires after ten
minutes and each successful continuation replaces its identifier.

For a machine policy, the final HTTP 201 returns `client_id` and
`client_secret` once. Use the pair as HTTP Basic credentials on routes
protected by the named policy. The authenticated subject is the account
that completed the workflow. Account changes invalidate its issued
credentials. An operator can revoke an individual credential with
`knurl -a auth --client-revoke -p deployment -c <client_id>`. For a
browser policy, choose `method = 'session'`. The final HTTP 204 sets the
policy's session cookie and the existing logout route revokes it.

## Machine authentication

Issue a client secret with `knurl -a auth --client-issue -p service -c deployment`.
This prints the secret once. Set `name = 'service'`, `method = 'machine'`, and
`store = './auth-state'` in the policy and attach it to the machine routes.
Each credential belongs to its named policy, so policies can share the same store.
Clients send HTTP Basic credentials over TLS. Use
`knurl -a auth --client-revoke -p service -c deployment` to revoke it, or issue it
again to rotate its secret.

For a single client, you can supply `client_id` and a random `client_secret`
directly in the Lua policy in place of `store`. To accept signed OAuth access
tokens from an external issuer, configure `oidc` in a machine policy.

```lua
local service <close> = assert(knurl.auth{
  name = 'service', method = 'machine',
  oidc = {
    issuer = 'https://identity.example.com',
    audience = 'https://api.example.com',
    scope = 'api.machine',
  },
})
assert(server:text{path = '/integration/health', body = 'ready', auth = service})
```

LoneJSON verifies the signature, issuer, audience, expiry, required scope and
subject. The default JOSE types are `at+jwt` and `application/at+jwt`.
Set `token_type` to require one specific type. Knurl discovers the JWKS endpoint over
HTTPS and refreshes cached keys on expiry or when an unfamiliar key ID
appears. An explicit `jwks_uri` skips discovery. You can seed that cache with
`jwks_json`, or set `pin_jwks = true` to use only the supplied keys.

Responses on authenticated routes use `Cache-Control: private, no-store`.
The native reverse proxy removes Knurl session cookies from default upstream
requests on all routes. It also drops the consumed machine `Authorization`
header.

## Opaque Bearer API keys

Issue a named key from an initialized private store. The command prints the
key once. Store it securely on the client and send it over HTTPS in
`Authorization: Bearer <key>`.

```sh
knurl -a auth -I -p api -k deployment
knurl -a auth -R -p api -k deployment
```

Configure a policy with the same store and policy name.

```lua
local api <close> = assert(knurl.auth{
  name = 'api', store = './auth-state', method = 'bearer',
})
assert(server:text{path = '/api/status', auth = api, body = 'ready'})
```

Reissuing the same key ID atomically replaces the old key. Revocation and
rotation apply to subsequent requests without restarting the server. Knurl
stores a keyed digest, and each key works only for its policy. Keys stay valid
until replaced or revoked. Basic credentials can use the same policy name and
client ID independently.

C hosts select `KNURL_AUTH_BEARER` in `knurl_auth_config.method`, set `json`
to the open store, and attach the policy to a route or group. Manage keys with
`knurl_auth_json_issue_bearer()` and `knurl_auth_json_revoke_bearer()` or
their receiver methods. A verified identity carries the key ID as its
`subject`. The native proxy strips the consumed Authorization header.

## OAuth2 for a reverse proxy

```lua
local upstream <close> = assert(knurl.oauth2{
  issuer = 'https://identity.example.com',
  client_id = 'gateway',
  client_secret = assert(os.getenv('UPSTREAM_CLIENT_SECRET')),
  scope = 'api.machine',
})
assert(server:proxy{
  path = '/gateway', target = 'https://api.example.com', oauth2 = upstream,
})
```

You can supply `token_endpoint` directly or discover it from `issuer`.
If a discovered endpoint fails during renewal, Knurl fetches the metadata
again and tries the replacement endpoint when it changes.
Knurl obtains and caches a Bearer token on a native worker. It renews before
expiry, retains rotating refresh tokens, and obtains new client-credentials
tokens when there is no refresh token or the issuer rejects it as invalid.
The proxy supplies the resulting `Authorization` header automatically. All
upstream targets must use HTTPS. The token endpoint uses
`client_secret_basic` by default and supports `client_secret_post = true`.
An upstream Bearer `invalid_token` response marks that token generation as
unusable. Knurl returns the upstream response and obtains a fresh token for a
later request. Proxy token acquisition and inbound JWT verification each use
a native executor separate from the one for local sign-in. Work for the same
OIDC issuer waits in the queue while a request for that issuer is running.
Proxy routes that share an OAuth2 client similarly queue behind that client's
acquisition or renewal, leaving other clients eligible to run.
Both the inbound OIDC and outbound OAuth2 configuration accept `ca_file`
for a private trust root. A Lua application worker can also call
`upstream:token()` for a separate outbound request. The call may wait for
the issuer and handles renewal internally.

## State and C backends

The built-in store writes a fixed set of files in one private directory.

- `accounts.json` holds users, salted password hashes, encrypted TOTP seeds
  and policy-scoped machine credentials.
- `sessions.json`, `email.json`, `totp.json` and `attempts.json` hold
  state for each flow and appear as they are used. Email and TOTP sessions
  are written to the same file as the factor they consume, in one atomic
  update. Ordered workflows keep pending steps and the final session or
  machine credential in the same file as the terminal factor. An email-first
  workflow with a password retains the original login name through the
  password step and checks that both proofs resolve to the same subject.
- `key` holds the owner-only encryption key. Back it up with the JSON files.

One interprocess lock protects updates and operations that read multiple files.
Knurl syncs and atomically replaces each changed JSON file. Disabling a user
changes the account revision, which invalidates existing sessions without a
session-file rewrite. TOTP replay checks use the enrollment ID so seed rotation
starts a new counter. Use `knurl -a auth --prune` to remove expired
state and machine credentials invalidated by local account changes. Run the
store on a local filesystem that supports advisory locks and atomic rename.

In C, set `backend` in `knurl_auth_config` to supply storage and
verification operations. For an external user backend, set `users` for
password verification and enrolled-email lookup. Set its stable `users_id`
to a name such as `staff-ldap`. Give every policy that uses this backend the
same ID and give each independent backend a distinct ID. The state backend
receives `users_id` in each exchange and uses it with the canonical subject
for account state. The verified identity also exposes `users_id`, including
as `req.auth.users_id` when available in Lua.

The JSON store lets independent backends share a state directory. For a scoped
operator enrollment, use `knurl -a auth -t -u alice --users-id staff-ldap`.
The same option applies to `--user-enable` and `--user-disable`. The external
backend manages passwords and email addresses.

A provider verifies one named user directly and returns its canonical subject.
The interface never requires account enumeration or retrieving password hashes
from the directory. Configure `send_email` to replace the native SMTP sender
with a C callback.

Backend callbacks can run concurrently in multiple threads and worker
processes. State operations must be atomic across them. Set `session_check`
in the C policy to revalidate the account after a valid session lookup.
`KNURL_OK` admits the request, `KNURL_EOF` denies it with HTTP 401, and a
provider failure returns HTTP 503. The callback runs after the store releases
its lock. Set `machine_check` for the equivalent check after machine credential
lookup. Machine workflows with a separate `users` backend require that
callback so directory disablement also revokes access through previously issued
credentials. The public `<knurl/auth.h>` header defines the callback contract and
operation inputs.
