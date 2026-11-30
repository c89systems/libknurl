#ifndef KNURL_AUTH_H
#define KNURL_AUTH_H

#include <knurl/common.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Retained policy that can be attached to inactive routes and groups. */
typedef struct knurl_auth knurl_auth;
/* Open private JSON authentication state directory. */
typedef struct knurl_auth_json knurl_auth_json;

/* Output buffer capacity for a NUL-terminated TOTP provisioning URI. */
#define KNURL_AUTH_TOTP_URI_CAPACITY 640
/* Output buffer capacity for an issued, NUL-terminated Bearer API key. */
#define KNURL_AUTH_BEARER_KEY_CAPACITY 136

/* Credential kind verified for a protected request. */
typedef enum knurl_auth_method {
    /* Browser session cookie. */
    KNURL_AUTH_SESSION = 1,
    /* Machine credential or JWT bearer token. */
    KNURL_AUTH_MACHINE,
    /* Opaque Bearer API key managed by the native JSON store. */
    KNURL_AUTH_BEARER
} knurl_auth_method;

/* Form used by a browser policy without an ordered factor workflow. */
typedef enum knurl_auth_login {
    /* Verify an account password. */
    KNURL_AUTH_LOGIN_PASSWORD = 0,
    /* Verify password and an enrolled TOTP code. */
    KNURL_AUTH_LOGIN_TOTP,
    /* Redeem a code sent to the account's enrolled email address. */
    KNURL_AUTH_LOGIN_EMAIL
} knurl_auth_login;

/* Select an ordered subset from email code, password, TOTP. TOTP requires
 * a preceding factor. Zero uses the single-form login selection. */
typedef enum knurl_auth_factor {
    KNURL_AUTH_FACTOR_EMAIL = 1,
    KNURL_AUTH_FACTOR_PASSWORD = 2,
    KNURL_AUTH_FACTOR_TOTP = 4
} knurl_auth_factor;

/* Verified, stable subject. Borrowed from a request or a native snapshot. */
typedef struct knurl_auth_identity {
    /* Credential kind accepted for this request. */
    knurl_auth_method method;
    /* Canonical NUL-terminated account or machine subject. */
    char subject[256];
    /* Stable external users backend ID. Empty for native accounts. */
    char users_id[129];
} knurl_auth_identity;

/* Operations selected by the native auth pipeline for a backend callback. */
typedef enum knurl_auth_operation {
    /* Charge a login attempt against the configured throttle. */
    KNURL_AUTH_ATTEMPT,
    /* Verify a password and return the canonical identity. */
    KNURL_AUTH_PASSWORD,
    /* Consume a valid TOTP code and issue a session atomically. */
    KNURL_AUTH_TOTP_SESSION,
    /* Resolve a login name to the canonical identity and delivery address. */
    KNURL_AUTH_EMAIL,
    /* Reserve a pending email-code delivery. */
    KNURL_AUTH_EMAIL_SAVE,
    /* Consume a delivered email code and issue a session atomically. */
    KNURL_AUTH_EMAIL_SESSION,
    /* Persist a new session for a verified identity. */
    KNURL_AUTH_SESSION_SAVE,
    /* Find a live session by its scoped digest. */
    KNURL_AUTH_SESSION_FIND,
    /* Invalidate a session by its scoped digest. */
    KNURL_AUTH_SESSION_REVOKE,
    /* Verify machine credentials and return the canonical identity. */
    KNURL_AUTH_MACHINE_VERIFY,
    /* Stage TOTP enrollment or rotation for the authenticated subject. */
    KNURL_AUTH_TOTP_ENROLL,
    /* Start a factor workflow at its first outstanding factor. */
    KNURL_AUTH_WORKFLOW_BEGIN,
    /* Retrieve the expected factor and account details for a workflow. */
    KNURL_AUTH_WORKFLOW_FIND,
    /* Consume a factor and advance or finish the workflow atomically. */
    KNURL_AUTH_WORKFLOW_STEP,
    /* Confirm a staged seed and invalidate prior account sessions. */
    KNURL_AUTH_TOTP_CONFIRM,
    /* Publish or discard the matching reserved email-code delivery. */
    KNURL_AUTH_EMAIL_FINISH
} knurl_auth_operation;

/* On PASSWORD, EMAIL, SESSION_FIND and MACHINE_VERIFY, return a canonical
 * subject in identity. EMAIL also returns the enrolled delivery address.
 * ATTEMPT limits login attempts per peer and scope. TOTP_SESSION and
 * EMAIL_SESSION verify the factor, consume it and create the session in one
 * transaction. TOTP_SESSION returns CONFLICT when a verified account needs
 * enrollment. EMAIL_SAVE reserves a pending delivery subject to a resend
 * limit and preserves the previous issued challenge. For an active email
 * workflow, WORKFLOW_BEGIN reserves its pending delivery and identifier.
 * EMAIL_FINISH receives the same digests and subject, with active set to
 * whether delivery succeeded. Atomically publish the pending challenge and
 * start the resend cooldown on success, or release its reservation on failure.
 * Apply completion only to the matching reservation. Pending deliveries
 * cannot be redeemed and must expire if the sender is interrupted.
 * TOTP_ENROLL receives a subject from a verified session. An empty secret
 * requests first enrollment, a code authorizes rotation. Verify the supplied
 * session digest and revision when staging the pending seed. Return its
 * provisioning URI. TOTP_CONFIRM verifies the code from that pending seed,
 * its lifetime and the same session digest. Replace the active seed and
 * invalidate old sessions in the same transaction on successful confirmation.
 * Session operations use an opaque digest scoped to the policy and host.
 * Strings are borrowed for the call. Zero the unused output fields.
 */
typedef struct knurl_auth_exchange {
    /* Stable policy name, used to isolate machine credentials. */
    const char *policy;
    /* Opaque namespace for this policy and downstream authority. */
    const char *scope;
    /* Login name for ATTEMPT, PASSWORD and EMAIL. Canonical subject for
     * TOTP, email challenge state and SESSION_SAVE. */
    const char *subject;
    /* Password, six-digit TOTP code, or the raw machine Authorization field,
     * supplied only to the corresponding verification operation. */
    const char *secret;
    /* Lowercase hex digest for session and email challenge state operations.
     */
    const char *digest;
    /* New session digest for factor/session operations. Existing session
     * digest for enrollment. Opaque delivery reservation for EMAIL_SAVE and
     * EMAIL_FINISH on a standalone email login. */
    const char *session_digest;
    /* Browser login selection for the configured policy. */
    knurl_auth_login login;
    /* Workflow callbacks receive the configured factors and current factor.
     * BEGIN stores next_workflow with its expected factor and optional email
     * code digest. active is false for a decoy enrollment challenge.
     * FIND returns factor, identity and revision for the workflow digest,
     * plus login_name for the password phase of an email-first workflow.
     * STEP checks the expected factor, canonical identity and revision
     * against the stored workflow. Core verifies PASSWORD before STEP.
     * STEP atomically consumes EMAIL (digest) or TOTP (secret), rotates to
     * next_workflow (if set), or creates the session or machine credential.
     * Without a workflow digest, STEP follows a verified initial password.
     * Bind all digests and writes to the supplied policy and scope. */
    unsigned int factors;
    /* Current or next required factor, as defined by the operation. */
    unsigned int factor;
    /* Digest identifying the current workflow. */
    const char *workflow;
    /* Digest for the workflow created or advanced by this operation. */
    const char *next_workflow;
    /* Identifier associated with a workflow-issued machine credential. */
    const char *client_id;
    /* Secret associated with a workflow-issued machine credential. */
    const char *client_secret;
    /* Active delivery or decoy status, with the meaning set by the operation.
     */
    int active;
    /* Effective client address after the server's trusted forwarding policy.
     */
    const char *peer;
    /* Expiry interval from the time of EMAIL_SAVE or SESSION_SAVE. */
    unsigned long lifetime_seconds;
    /* Canonical identity supplied or returned by the selected operation. */
    knurl_auth_identity identity;
    /* NUL-terminated email address returned by email account lookup. */
    char email[255];
    /* Optional opaque credential revision, propagated to the state backend
     * when both operations use the same provider. */
    char revision[33];
    /* Provisioning URI returned when the backend stages a TOTP seed. */
    char totp_uri[KNURL_AUTH_TOTP_URI_CAPACITY];
    /* Pair with subject for account state. Empty for native accounts. */
    const char *users_id;
    /* Original login name supplied by WORKFLOW_BEGIN when an email-first
     * workflow requires a password. Preserve it through the password phase. */
    char login_name[129];
} knurl_auth_exchange;

/* Runs on a native worker. Return EOF for a denial or missing entry,
 * LIMIT for throttling, and another terminal failure for backend errors.
 * State operations must be atomic across processes/threads. A provider may
 * implement only the operations used by the configured policies. */
typedef knurl_status (*knurl_auth_backend_fn)(knurl_auth_operation,
                                              knurl_auth_exchange *, void *,
                                              knurl_error *);
/* Deliver the six-digit code to the enrolled address on an auth worker. */
typedef knurl_status (*knurl_auth_email_fn)(const char *, const char *, void *,
                                            knurl_error *);
/* Account revalidation after credential lookup, on a native worker.
 * Return OK to admit, EOF to deny, or another terminal status when the
 * identity provider is unavailable. */
typedef knurl_status (*knurl_auth_session_check_fn)(const knurl_auth_identity *,
                                                    void *, knurl_error *);

/* Settings for native email-code delivery. */
typedef struct knurl_auth_smtp {
    /* SMTP URL, using smtp:// for mandatory STARTTLS or smtps:// for TLS. */
    const char *url;
    /* Envelope sender and From address. */
    const char *from;
    /* Optional SMTP login name. */
    const char *username;
    /* SMTP password paired with username. */
    const char *password;
    /* Optional CA bundle path. NULL uses system trust. */
    const char *ca_file;
    /* Total transfer timeout in milliseconds. Zero selects 10000. */
    long timeout_ms;
} knurl_auth_smtp;

/* JWT bearer validation. By default, discover the issuer's JWKS URI and
 * refresh signing keys as needed. jwks_json can seed the cache when jwks_uri
 * is explicit. Set pin_jwks to use only those configured keys. */
typedef struct knurl_auth_oidc {
    /* Required HTTPS issuer identifier to verify in incoming tokens. */
    const char *issuer;
    /* Required audience in incoming tokens. */
    const char *audience;
    /* Explicit HTTPS signing-key endpoint. NULL permits discovery. */
    const char *jwks_uri;
    /* Optional JSON signing-key set used to seed or pin the cache. */
    const char *jwks_json;
    /* Required scope in incoming tokens. */
    const char *scope;
    /* Defaults to at+jwt and application/at+jwt. Set to one explicit type. */
    const char *token_type;
    /* Optional CA bundle path for issuer discovery and key fetches. */
    const char *ca_file;
    /* Use only jwks_json keys and skip network discovery and refresh. */
    int pin_jwks;
} knurl_auth_oidc;

/* Owned client with a process-local token cache. */
typedef struct knurl_oauth2_client knurl_oauth2_client;
/* OAuth 2.0 client-credentials grant. Configure an HTTPS issuer for discovery
 * or an explicit HTTPS token_endpoint. Defaults to client_secret_basic.
 * The process-local cache acquires and renews the bearer token on demand. */
typedef struct knurl_oauth2_config {
    /* HTTPS issuer for token endpoint discovery. */
    const char *issuer;
    /* Explicit HTTPS token endpoint, taking precedence over discovery. */
    const char *token_endpoint;
    /* Required client identifier. */
    const char *client_id;
    /* Required secret paired with the client identifier. */
    const char *client_secret;
    /* Optional requested OAuth scope string. */
    const char *scope;
    /* Optional audience form parameter. */
    const char *audience;
    /* Optional resource form parameter. */
    const char *resource;
    /* Optional CA bundle path. NULL uses system trust. */
    const char *ca_file;
    /* Send credentials as form fields instead of HTTP Basic. */
    int client_secret_post;
} knurl_oauth2_config;

/* Copy the configuration and open an empty token cache. Acquisition is lazy. */
KNURL_API knurl_status knurl_oauth2_client_new(const knurl_oauth2_config *,
                                               knurl_oauth2_client **,
                                               knurl_error *);
/* Release the caller's reference. Attached routes retain their references. */
KNURL_API void knurl_oauth2_client_close(knurl_oauth2_client *);
/* Return a copied access token, with automatic renewal. This can block on
 * HTTPS I/O. Call from an application worker, never from the event loop. */
KNURL_API knurl_status knurl_oauth2_client_token(knurl_oauth2_client *, char *,
                                                 size_t, knurl_error *);
/* Obtain and attach an outbound bearer token on a native worker. All route
 * targets, including alternatives, must use HTTPS. The route retains client. */
KNURL_API knurl_status knurl_route_set_proxy_oauth2(knurl_route *,
                                                    knurl_oauth2_client *,
                                                    knurl_error *);

typedef struct knurl_auth_config {
    /* Required policy identifier. Distinct browser policies use distinct
     * names so a session issued under one cannot satisfy another. */
    const char *name;
    /* Select browser sessions, machine credentials or opaque Bearer keys.
     * Bearer policies require a JSON store. */
    knurl_auth_method method;
    /* Browser login form when factors is zero. */
    knurl_auth_login login;
    /* Ordered factor mask. Zero selects the login form. */
    unsigned int factors;
    /* State backend. A configured JSON store supplies the default. */
    knurl_auth_backend_fn backend;
    /* Borrowed context for backend through policy retirement. */
    void *userdata;
    /* Optional separate backend for PASSWORD and EMAIL. */
    knurl_auth_backend_fn users;
    /* Borrowed context for the separate users backend. */
    void *users_userdata;
    /* Optional retained JSON store for the default backend. */
    knurl_auth_json *json;
    /* Optional email delivery callback. NULL selects native SMTP. */
    knurl_auth_email_fn send_email;
    /* Borrowed context for send_email through policy retirement. */
    void *email_userdata;
    /* Native SMTP settings for policies that deliver email codes. */
    knurl_auth_smtp smtp;
    /* Session lifetime in seconds. Zero selects eight hours. */
    unsigned long session_seconds;
    /* Hex-encoded 32-byte secret for email challenge digests. A JSON store
     * supplies its own key when this is omitted. */
    const char *email_key;
    /* Machine-only alternatives to a backend. Configure a Basic credential
     * pair or JWT bearer validation. Use a random client secret. */
    const char *client_id;
    /* Secret paired with client_id for a built-in Basic credential. */
    const char *client_secret;
    /* Optional JWT bearer validation for machine authentication. */
    knurl_auth_oidc oidc;
    /* Revalidate an account after a session lookup on a native worker. */
    knurl_auth_session_check_fn session_check;
    /* Borrowed context for session_check. */
    void *session_check_userdata;
    /* Revalidate the identity on machine or Bearer admission after lookup.
     * Required for a machine workflow using a separate users backend. */
    knurl_auth_session_check_fn machine_check;
    /* Borrowed context for machine_check. */
    void *machine_check_userdata;
    /* Required stable ID when users is set. All policies for the same
     * user backend share an ID. Distinct backends use distinct IDs. */
    const char *users_id;
} knurl_auth_config;

/* Initialize a browser-session policy using the password form. */
KNURL_API void knurl_auth_config_init(knurl_auth_config *);
/* Copy configuration strings and retain the configured JSON store.
 * Custom callback userdata stays borrowed through all attached routes and
 * in-flight tasks. */
KNURL_API knurl_status knurl_auth_new(const knurl_auth_config *, knurl_auth **,
                                      knurl_error *);
/* Release one owned policy reference. Distinct owners may close concurrently.
 * The final release destroys the policy. NULL is accepted. */
KNURL_API void knurl_auth_close(knurl_auth *);
/* Retain the policy on an inactive route. NULL clears the explicit policy.
 * An explicit policy takes precedence over the group's default. */
KNURL_API knurl_status knurl_route_set_auth(knurl_route *, knurl_auth *,
                                            knurl_error *);
/* Retain the default policy on an inactive group. NULL clears it. */
KNURL_API knurl_status knurl_route_group_set_auth(knurl_route_group *,
                                                  knurl_auth *, knurl_error *);
/* Borrow the verified identity until request close. NULL means unverified. */
KNURL_API const knurl_auth_identity *knurl_request_auth(const knurl_request *);

/* Native authentication endpoint to register for a policy. */
typedef enum knurl_auth_endpoint {
    /* Verify the selected browser login form and issue a session. */
    KNURL_AUTH_LOGIN,
    /* Queue an email code for the enrolled address. */
    KNURL_AUTH_EMAIL_START,
    /* Revoke and clear an active session cookie. */
    KNURL_AUTH_LOGOUT,
    /* Authorize with this policy's session cookie. POST an empty form to
     * stage enrollment or code=<current TOTP> to stage rotation. POST
     * confirm=<new TOTP> with the same session to activate the new seed. */
    KNURL_AUTH_TOTP_ENROLL_ENDPOINT,
    /* Start or continue the configured factor workflow. A form has either
     * username and its first factor, or workflow and the requested factor.
     * Terminal results are a session cookie or fresh Basic credentials. */
    KNURL_AUTH_WORKFLOW
} knurl_auth_endpoint;
/* Register a native HTTPS POST endpoint at an exact path. The endpoint retains
 * the policy, accepts application/x-www-form-urlencoded input, and stages
 * replies for any configured after-hook. */
KNURL_API knurl_status knurl_auth_route(knurl_router *, const char *,
                                        knurl_auth *, knurl_auth_endpoint,
                                        knurl_route **, knurl_error *);

/* Initialize the private state directory before opening it. Use a local
 * filesystem that supports flock and atomic replacement. */
KNURL_API knurl_status knurl_auth_json_init(const char *, knurl_error *);
/* Open an initialized private state directory with its existing key. */
KNURL_API knurl_status knurl_auth_json_open(const char *, knurl_auth_json **,
                                            knurl_error *);
/* Release one owned store reference. Distinct owners may close concurrently.
 * The final release destroys the store handle. NULL is accepted. */
KNURL_API void knurl_auth_json_close(knurl_auth_json *);
/* Account administration operation for knurl_auth_json_admin(). */
typedef enum knurl_auth_admin {
    /* Set a password using the supplied value. */
    KNURL_AUTH_USER_PASSWORD,
    /* Set the delivery address using the supplied value. */
    KNURL_AUTH_USER_EMAIL,
    /* Enable account access. */
    KNURL_AUTH_USER_ENABLE,
    /* Disable account access and invalidate account state. */
    KNURL_AUTH_USER_DISABLE
} knurl_auth_admin;
/* Update an account in the supplied users backend namespace. Pass NULL
 * for the native account namespace. Password and email are managed by
 * the external user backend when an ID is supplied. Use NULL for operations
 * with no value. Account changes revoke its sessions.
 */
KNURL_API knurl_status knurl_auth_json_admin(knurl_auth_json *,
                                             knurl_auth_admin,
                                             const char *users_id,
                                             const char *subject,
                                             const char *value, knurl_error *);
/* Issue or rotate a Basic credential within the named policy. */
KNURL_API knurl_status knurl_auth_json_issue(knurl_auth_json *, const char *,
                                             const char *, char[65],
                                             knurl_error *);
/* Revoke the named Basic credential within the supplied policy. */
KNURL_API knurl_status knurl_auth_json_revoke(knurl_auth_json *, const char *,
                                              const char *, knurl_error *);
/* Issue or rotate a Bearer API key by policy and key ID. Writes the key
 * to out only on success. The store persists a keyed digest. */
KNURL_API knurl_status knurl_auth_json_issue_bearer(
    knurl_auth_json *, const char *policy, const char *key_id,
    char out[KNURL_AUTH_BEARER_KEY_CAPACITY], knurl_error *);
/* Revoke a Bearer API key by policy and key ID. */
KNURL_API knurl_status knurl_auth_json_revoke_bearer(knurl_auth_json *,
                                                     const char *policy,
                                                     const char *key_id,
                                                     knurl_error *);
/* Generate and store an encrypted TOTP enrollment and return its URI once.
 * Pass NULL for the native users backend ID. Nonzero rotate permits
 * replacing an existing enrollment. */
KNURL_API knurl_status knurl_auth_json_enroll_totp(
    knurl_auth_json *, const char *users_id, const char *subject, int rotate,
    char[KNURL_AUTH_TOTP_URI_CAPACITY], knurl_error *);
/* Remove expired sessions, challenges and throttle records. */
KNURL_API knurl_status knurl_auth_json_prune(knurl_auth_json *, knurl_error *);

struct knurl_auth_impl;
struct knurl_auth_json_impl;
struct knurl_oauth2_client_impl;

/* Policy returned by knurl_auth_new(). Routes and jobs retain it. */
struct knurl_auth {
    /* Release one owned policy reference. Distinct owners may close
     * concurrently. The final release destroys the policy. */
    void (*close)(knurl_auth *self);
    struct knurl_auth_impl *impl;
};

/* Store returned by knurl_auth_json_open(). Methods share the free functions'
 * ownership, output and error contracts. */
struct knurl_auth_json {
    /* Release one owned store reference. Distinct owners may close
     * concurrently. The final release destroys the store handle. */
    void (*close)(knurl_auth_json *self);
    /* Update an account and revoke its sessions. NULL users_id selects
     * native accounts. */
    knurl_status (*admin)(knurl_auth_json *self, knurl_auth_admin,
                          const char *users_id, const char *subject,
                          const char *value, knurl_error *);
    /* Issue or rotate a Basic credential and return its generated secret. */
    knurl_status (*issue)(knurl_auth_json *self, const char *policy,
                          const char *subject, char secret[65], knurl_error *);
    /* Revoke the named Basic credential within the supplied policy. */
    knurl_status (*revoke)(knurl_auth_json *self, const char *policy,
                           const char *subject, knurl_error *);
    /* Store an encrypted enrollment and return its provisioning URI once. */
    knurl_status (*enroll_totp)(knurl_auth_json *self, const char *users_id,
                                const char *subject, int rotate,
                                char uri[KNURL_AUTH_TOTP_URI_CAPACITY],
                                knurl_error *);
    /* Remove expired sessions, challenges and throttle records. */
    knurl_status (*prune)(knurl_auth_json *self, knurl_error *);
    struct knurl_auth_json_impl *impl;
    /* Issue or rotate a Bearer API key and return it on success. */
    knurl_status (*issue_bearer)(knurl_auth_json *self, const char *policy,
                                 const char *key_id,
                                 char out[KNURL_AUTH_BEARER_KEY_CAPACITY],
                                 knurl_error *);
    /* Revoke a Bearer API key by policy and key ID. */
    knurl_status (*revoke_bearer)(knurl_auth_json *self, const char *policy,
                                  const char *key_id, knurl_error *);
};

/* Client returned by knurl_oauth2_client_new(). Token retrieval may block. */
struct knurl_oauth2_client {
    /* Release the caller's client reference. */
    void (*close)(knurl_oauth2_client *self);
    /* Copy a bearer access token, renewing it over HTTPS when needed. */
    knurl_status (*token)(knurl_oauth2_client *self, char *out, size_t capacity,
                          knurl_error *);
    struct knurl_oauth2_client_impl *impl;
};

#ifdef __cplusplus
}
#endif
#endif
