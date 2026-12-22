/* Startup ordering with fake USB and kernel: no host connection is involved. */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
struct payload_info { int usb_mode, autoboot; };
static int screen_quiet, usb_ok, kernel_ok, logs_ram_only, menu_requested;
static char calls[64];
static void note(char c) { size_t n = strlen(calls); calls[n] = c; calls[n + 1] = 0; }
static int usb_start(void) { note('U'); return usb_ok; }
static int run_kernel(int a, int b) { assert(a == 0 && b == 0); note('K'); return kernel_ok; }
static void set_result(const char *s, uint64_t a, uint64_t b) { (void)a; (void)b; note(*s == 'r' ? 'R' : 'N'); }
static void compose_logs(const void *p, int n) { assert(p == NULL && n == 0); note('C'); }
static void flush_log(void) { note('F'); }
static void usb_command_loop(void) { note('L'); }
static void offmode_prepare_charging(void) { }
static void lastlog_load(void) { }
static int boot_ab_restored, slots_kept;
static void boot_slot_keep(void) { slots_kept++; }
static void offmode_power_off(void) { note('O'); }
static void smb5_apsd_kick(int host) { assert(host == usb_ok); }
enum boot_menu_choice { BOOT_MENU_HAKIOS, BOOT_MENU_RESET, BOOT_MENU_CHARGE, BOOT_MENU_FASTBOOT, BOOT_MENU_OFF };
static int menu_choice;
static enum boot_menu_choice boot_menu(int with_usb) { (void)with_usb; note('M'); return (enum boot_menu_choice)menu_choice; }
static void offmode_charge(int with_usb) { assert(with_usb == usb_ok); note('W'); }
#include "../arch/arm64/boot/src/start.c"
static void check(int usb, int auto_boot, int ready, int kernel, const char *expected)
{
    struct payload_info pi = {usb, auto_boot};
    calls[0] = 0; screen_quiet = 0; usb_ok = ready; kernel_ok = kernel;
    start_payload(&pi, menu_requested);
    assert(strcmp(calls, expected) == 0);
    assert(screen_quiet == (usb && auto_boot && ready && (!menu_requested || menu_choice != BOOT_MENU_FASTBOOT)));
    assert(logs_ram_only == auto_boot);
}
int main(int argc, char **argv)
{
    if (argc == 1) { puts("startup"); return 0; }
    assert(strcmp(argv[1], "startup") == 0);
    check(0, 0, 0, 1, "K");
    check(1, 0, 1, 1, "UFL");
    check(1, 1, 1, 1, "URKFL");
    check(1, 1, 0, 1, "UK");
    check(1, 1, 1, 0, "URKNCFL");
    menu_requested = 1;
    check(1, 1, 1, 1, "UMRKFL");
    check(1, 0, 1, 1, "UFL");
    menu_choice = BOOT_MENU_FASTBOOT;
    check(1, 1, 1, 1, "UMFL");
    menu_requested = 0;
    check(1, 1, 1, 1, "URKFL");
    menu_requested = 1;
    menu_choice = BOOT_MENU_CHARGE;
    check(1, 1, 1, 1, "UMWRKFL");
    menu_choice = BOOT_MENU_OFF;
    check(1, 1, 1, 1, "UMORKFL");
    assert(slots_kept == 11);
    boot_ab_restored = 1;
    check(1, 1, 1, 1, "UMORKFL");
    assert(slots_kept == 11);
    puts("loader_start_test: ok");
    return 0;
}
