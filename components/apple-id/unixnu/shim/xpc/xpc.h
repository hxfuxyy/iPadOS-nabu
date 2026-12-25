/* SPDX-License-Identifier: MIT */
/* The part of <xpc/xpc.h> that compat/ uses: Theos' iPhoneOS SDK has libxpc's symbols and not its headers. */
#ifndef HAKIOS_XPC_SHIM_H
#define HAKIOS_XPC_SHIM_H

#include <dispatch/dispatch.h>
#include <os/object.h>
#include <stdint.h>

#define XPC_RETURNS_RETAINED OS_OBJECT_RETURNS_RETAINED

OS_OBJECT_DECL(xpc_object);
typedef xpc_object_t xpc_connection_t;
typedef xpc_object_t xpc_endpoint_t;
typedef const struct _xpc_type_s *xpc_type_t;
typedef void (^xpc_handler_t)(xpc_object_t object);

#ifdef __cplusplus
extern "C" {
#endif

xpc_connection_t xpc_connection_create(const char *name, dispatch_queue_t targetq) XPC_RETURNS_RETAINED;
xpc_connection_t xpc_connection_create_mach_service(const char *name, dispatch_queue_t targetq,
    uint64_t flags) XPC_RETURNS_RETAINED;
xpc_connection_t xpc_connection_create_from_endpoint(xpc_endpoint_t endpoint) XPC_RETURNS_RETAINED;
xpc_endpoint_t xpc_endpoint_create(xpc_connection_t connection) XPC_RETURNS_RETAINED;
void xpc_connection_set_event_handler(xpc_connection_t connection, xpc_handler_t handler);
void xpc_connection_set_target_queue(xpc_connection_t connection, dispatch_queue_t targetq);
void xpc_connection_resume(xpc_connection_t connection);
void xpc_connection_cancel(xpc_connection_t connection);

#ifdef __cplusplus
}
#endif

#endif
