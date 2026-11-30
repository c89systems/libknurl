#ifndef KNURL_ACL_H
#define KNURL_ACL_H
#include <knurl/mmdb.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Reusable owned ACL. Routes retain their own references. */
typedef struct knurl_acl knurl_acl;
/* Decision used when neither allow nor deny rules match. */
typedef enum knurl_acl_policy {
    /* Admit an unmatched client. */
    KNURL_ACL_ALLOW = 0,
    /* Deny an unmatched client. */
    KNURL_ACL_DENY = 1
} knurl_acl_policy;
/* Entries within a set are alternatives. All strings are copied. */
typedef struct knurl_acl_rules {
    /* Numeric addresses, CIDRs or forward-DNS hostnames. */
    const char *const *addresses;
    /* Number of entries in addresses. */
    size_t address_count;
    /* Uppercase two-letter country codes. */
    const char *const *countries;
    /* Number of entries in countries. */
    size_t country_count;
    /* Include clients with a valid lookup and no country result. */
    int unknown;
} knurl_acl_rules;
/* Forward-only resolver, called outside request handling. Fill at most
 * capacity normalized numeric addresses; report overflow as LIMIT, never
 * truncate. Dynamic resolvers must be thread-safe and must not access Lua or
 * HTTP handles. Retain userdata through ACL retirement. */
typedef knurl_status (*knurl_acl_resolve_fn)(const char *hostname,
                                             knurl_mmdb_address *addresses,
                                             size_t capacity, size_t *count,
                                             void *userdata,
                                             knurl_error *error);
/* Configure rule precedence, address selection, DNS and country lookup. */
typedef struct knurl_acl_config {
    /* Fallback decision. The zero default is allow. */
    knurl_acl_policy policy;
    /* Explicit rule sets. Deny matches take precedence over allow matches. */
    knurl_acl_rules allow, deny;
    /* False selects effective client, true selects actual connection peer. */
    int use_peer;
    /* Zero resolves once; positive milliseconds opt into debounced refresh. */
    long dns_refresh_ms;
    /* Zero selects 64 addresses per hostname; maximum 1024. */
    size_t dns_max_addresses;
    /* Zero selects a 10 second background deadline. */
    long dns_timeout_ms;
    /* Optional forward resolver. NULL selects the system resolver. */
    knurl_acl_resolve_fn resolve;
    /* Borrowed context for resolve through ACL retirement. */
    void *resolve_userdata;
    /* Copied path, opened at preparation. Mutually exclusive with provider. */
    const char *country_database;
    /* Borrowed provider. Keep alive until every ACL reference is released. */
    knurl_mmdb *country_provider;
    /* Owned MMDB reader limit; zero selects its 512 KiB default. */
    size_t max_heap_bytes;
} knurl_acl_config;
/* Set the default allow policy and clear overrides. */
KNURL_API void knurl_acl_config_init(knurl_acl_config *);
/* Inert construction. No DNS, files, threads or server initialization. */
KNURL_API knurl_status knurl_acl_new(const knurl_acl_config *, knurl_acl **,
                                     knurl_error *);
/* Acquire one owned reference. Release it with knurl_acl_close(). */
KNURL_API knurl_status knurl_acl_retain(knurl_acl *, knurl_error *);
/* Synchronous preparation/refresh for standalone hosts, never a request API.
 * AGAIN means not due or another refresh is running. Failures close admission
 * until a successful refresh; startup-only successful ACLs never resolve again.
 */
KNURL_API knurl_status knurl_acl_refresh(knurl_acl *, knurl_error *);
/* Never resolves DNS. NULL effective uses peer. Clears allowed on errors.
 * Unprepared/unavailable ACLs fail closed; callers must honor returned status.
 * Concurrent check/refresh is safe. Fork and final close require quiescent
 * users. */
KNURL_API knurl_status knurl_acl_check(knurl_acl *,
                                       const knurl_mmdb_address *peer,
                                       const knurl_mmdb_address *effective,
                                       int *allowed, knurl_error *);
/* Release one owned reference; NULL is accepted. */
KNURL_API knurl_status knurl_acl_close(knurl_acl *, knurl_error *);
/* Borrow this method table from a handle created by knurl_acl_new(). */
struct knurl_acl {
    /* Acquire another owned reference. */
    knurl_status (*retain)(knurl_acl *, knurl_error *);
    /* Prepare or refresh rules synchronously. AGAIN means no work is due or
     * a refresh is running. Call outside the request loop. */
    knurl_status (*refresh)(knurl_acl *, knurl_error *);
    /* Check prepared rules without DNS. Failure clears the admission output. */
    knurl_status (*check)(knurl_acl *, const knurl_mmdb_address *,
                          const knurl_mmdb_address *, int *, knurl_error *);
    /* Release one owned reference. Quiesce users before final close. */
    knurl_status (*close)(knurl_acl *, knurl_error *);
    struct knurl_acl_impl *impl;
};
#ifdef __cplusplus
}
#endif
#endif
