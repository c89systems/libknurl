#ifndef KNURL_PROXY_LOCAL_H
#define KNURL_PROXY_LOCAL_H

#include "proxy_headers.h"
#include "proxy_route_internal.h"

struct knurl_proxy_local_response_impl {
    knurl_proxy_headers headers;
    unsigned char *body;
    size_t body_length;
    int status;
    knurl_status failure;
};

knurl_proxy_local_response
knurl_proxy_local_view(struct knurl_proxy_local_response_impl *impl);
void knurl_proxy_local_init(struct knurl_proxy_local_response_impl *response);
void knurl_proxy_local_cleanup(
    struct knurl_proxy_local_response_impl *response);
knurl_status
knurl_proxy_local_set(struct knurl_proxy_local_response_impl *response,
                      int status, const void *body, size_t body_length,
                      knurl_error *error);

/* Run the optional hook and fill a complete 502/504 response on fallback. */
void knurl_proxy_local_error(const knurl_proxy_route_data *route,
                             const knurl_error *cause, int default_status,
                             struct knurl_proxy_local_response_impl *response);

#endif
