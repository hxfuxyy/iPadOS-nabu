// SPDX-License-Identifier: GPL-3.0-or-later
//
// HakiOS: from iauth's tweak_inject.mm, without its plug-in loader (kern.exec_inject inserts the library).
// Process-scoped DYLD_INTERPOSE:
//   1. Keychain akpu/SecAccessControl -> cku remap (auth & store processes)
//   2. FairPlay Mach/XPC lookup short-circuit (store processes, since fairplayd.H2 is disabled)
//
// For non-matching processes (including SpringBoard and unrelated apps), every hook
// returns immediately with near-zero overhead.

#import <CoreFoundation/CoreFoundation.h>
#import <Security/Security.h>
#include <dlfcn.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef DYLD_INTERPOSE
#define DYLD_INTERPOSE(_replacement, _replacee) \
  __attribute__((used)) static struct { \
    const void *replacement; \
    const void *replacee; \
  } _interpose_##_replacee __attribute__((section("__DATA,__interpose"))) = { \
      (const void *)(unsigned long)&_replacement, \
      (const void *)(unsigned long)&_replacee \
  }
#endif

extern "C" {
int bootstrap_look_up(uint32_t bp, const char *service_name, uint32_t *sp);
int bootstrap_look_up2(uint32_t bp, const char *service_name, uint32_t *sp, pid_t target_pid, uint64_t flags);
void *hakios_orig_xpc_create_mach(const char *name, void *targetq, uint64_t flags)
    __asm__("_xpc_connection_create_mach_service");
void *xpc_connection_create(const char *name, void *targetq);
void *xpc_endpoint_create(void *connection);
void *xpc_connection_create_from_endpoint(void *endpoint);
void xpc_connection_set_target_queue(void *connection, void *targetq);
void xpc_connection_set_event_handler(void *connection, void (^handler)(void *event));
void xpc_connection_cancel(void *connection);
void xpc_connection_resume(void *connection);
void xpc_release(void *object);
}

static bool g_proc_checked = false;
static bool g_kc_remap_enabled = false;
static bool g_fp_guard_enabled = false;
static __thread int t_in_sec_item = 0;
static __thread int t_in_fp_xpc = 0;

static void check_proc_once(void) {
  if (g_proc_checked) return;
  const char *p = getprogname();
  static const char *const kKcProcs[] = {
      "akd", "accountsd", "appleaccountd", "cdpd", "cloudd", "apsd",
      "ind", "identityservicesd", "familycircled", "Preferences",
      "AppStore", "appstored", "amsaccountsd", "itunesstored", "amsengagementd",
      "storekitd", "jetpackassetd", "MobileStore", "Setup", "PurpleBuddy",
  };
  static const char *const kStoreProcs[] = {
      "AppStore", "appstored", "amsaccountsd", "itunesstored", "amsengagementd",
      "storekitd", "jetpackassetd", "MobileStore", "Weather", "weatherd",
      "WeatherWidget", "Stocks", "Music", "accountsd",
  };
  if (p) {
    for (size_t i = 0; i < sizeof(kKcProcs) / sizeof(kKcProcs[0]); ++i) {
      if (strcmp(p, kKcProcs[i]) == 0) {
        g_kc_remap_enabled = true;
        break;
      }
    }
    for (size_t i = 0; i < sizeof(kStoreProcs) / sizeof(kStoreProcs[0]); ++i) {
      if (strcmp(p, kStoreProcs[i]) == 0) {
        g_fp_guard_enabled = true;
        break;
      }
    }
  }
  g_proc_checked = true;
}

static bool is_fairplay_service_name(const char *name) {
  if (!name) return false;
  return strncmp(name, "com.apple.fairplayd", 19) == 0 ||
         strncmp(name, "com.apple.fpsd", 14) == 0;
}

// --- Keychain akpu -> cku interpose ---

static CFDictionaryRef adjust_kc_dict(CFDictionaryRef dict) {
  if (!dict || CFGetTypeID(dict) != CFDictionaryGetTypeID()) return NULL;
  CFTypeRef ac = CFDictionaryGetValue(dict, kSecAttrAccessControl);
  CFTypeRef acc = CFDictionaryGetValue(dict, kSecAttrAccessible);
  bool need = false;
  if (ac != NULL) {
    need = true;
  } else if (acc != NULL && CFGetTypeID(acc) == CFStringGetTypeID() &&
             CFEqual(acc, kSecAttrAccessibleWhenPasscodeSetThisDeviceOnly)) {
    need = true;
  }
  if (!need) return NULL;
  CFMutableDictionaryRef copy = CFDictionaryCreateMutableCopy(kCFAllocatorDefault, 0, dict);
  if (!copy) return NULL;
  if (ac != NULL) CFDictionaryRemoveValue(copy, kSecAttrAccessControl);
  CFDictionarySetValue(copy, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly);
  return copy;
}

static OSStatus hook_SecItemAdd(CFDictionaryRef attributes, CFTypeRef *result) {
  check_proc_once();
  if (t_in_sec_item == 0 && g_kc_remap_enabled) {
    CFDictionaryRef adj = adjust_kc_dict(attributes);
    if (adj) {
      t_in_sec_item++;
      OSStatus st = SecItemAdd(adj, result);
      t_in_sec_item--;
      CFRelease(adj);
      return st;
    }
  }
  return SecItemAdd(attributes, result);
}

static OSStatus hook_SecItemUpdate(CFDictionaryRef query, CFDictionaryRef attrs) {
  check_proc_once();
  if (t_in_sec_item == 0 && g_kc_remap_enabled) {
    CFDictionaryRef adjQ = adjust_kc_dict(query);
    CFDictionaryRef adjA = adjust_kc_dict(attrs);
    if (adjQ || adjA) {
      t_in_sec_item++;
      OSStatus st = SecItemUpdate(adjQ ? adjQ : query, adjA ? adjA : attrs);
      t_in_sec_item--;
      if (adjQ) CFRelease(adjQ);
      if (adjA) CFRelease(adjA);
      return st;
    }
  }
  return SecItemUpdate(query, attrs);
}

// --- FairPlay IPC short-circuit (fairplayd.H2 is disabled on iDroid) ---

static int hook_bootstrap_look_up(uint32_t bp, const char *service_name, uint32_t *sp) {
  check_proc_once();
  if (g_fp_guard_enabled && is_fairplay_service_name(service_name)) {
    if (sp) *sp = 0;
    return 1102;  // BOOTSTRAP_UNKNOWN_SERVICE
  }
  return bootstrap_look_up(bp, service_name, sp);
}

static int hook_bootstrap_look_up2(uint32_t bp, const char *service_name, uint32_t *sp,
                                   pid_t target_pid, uint64_t flags) {
  check_proc_once();
  if (g_fp_guard_enabled && is_fairplay_service_name(service_name)) {
    if (sp) *sp = 0;
    return 1102;  // BOOTSTRAP_UNKNOWN_SERVICE
  }
  return bootstrap_look_up2(bp, service_name, sp, target_pid, flags);
}

static void *hook_xpc_create_mach(const char *name, void *targetq, uint64_t flags) {
  check_proc_once();
  if (g_fp_guard_enabled && t_in_fp_xpc == 0 && is_fairplay_service_name(name)) {
    t_in_fp_xpc++;
    void *client = NULL;
    void *listener = xpc_connection_create(NULL, NULL);
    if (listener) {
      void *ep = xpc_endpoint_create(listener);
      if (ep) {
        client = xpc_connection_create_from_endpoint(ep);
        if (client && targetq) xpc_connection_set_target_queue(client, targetq);
        xpc_release(ep);
      }
      xpc_connection_set_event_handler(listener, ^(void *) {});
      xpc_connection_cancel(listener);
      xpc_connection_resume(listener);
      xpc_release(listener);
    }
    t_in_fp_xpc--;
    if (client) return client;
  }
  return hakios_orig_xpc_create_mach(name, targetq, flags);
}

DYLD_INTERPOSE(hook_SecItemAdd, SecItemAdd);
DYLD_INTERPOSE(hook_SecItemUpdate, SecItemUpdate);
DYLD_INTERPOSE(hook_bootstrap_look_up, bootstrap_look_up);
DYLD_INTERPOSE(hook_bootstrap_look_up2, bootstrap_look_up2);
DYLD_INTERPOSE(hook_xpc_create_mach, hakios_orig_xpc_create_mach);

// --- HakiOS: the network path ---
// The path of some daemons stays "unsatisfied" although the network works, and NSURLSession then fails every request
// with -1009 without trying. Let it try: a network that is really away still gives an error.

typedef unsigned int hakios_path_status_t;  // invalid 0, satisfied 1, unsatisfied 2, satisfiable 3
extern "C" hakios_path_status_t nw_path_get_status(void *path);

static hakios_path_status_t hook_nw_path_get_status(void *path) {
  hakios_path_status_t s = nw_path_get_status(path);
  check_proc_once();
  const char *p = getprogname();
  if ((g_kc_remap_enabled || g_fp_guard_enabled) && (s == 0u || s == 2u) && p && strcmp(p, "AppStore") != 0) return 1u;
  return s;
}
DYLD_INTERPOSE(hook_nw_path_get_status, nw_path_get_status);
