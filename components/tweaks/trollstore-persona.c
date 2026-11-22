/* TrollStore's spawnRoot requests persona 99, which is not guaranteed to exist here.
 * The immutable embedded helper is set-ID root instead. These interposers only load
 * into TrollStore, leaving the system's real persona calls untouched. */
#include <spawn.h>
#include <sys/types.h>
#include <stdint.h>
extern int posix_spawnattr_set_persona_np(const posix_spawnattr_t *, uid_t, uint32_t);
extern int posix_spawnattr_set_persona_uid_np(const posix_spawnattr_t *, uid_t);
extern int posix_spawnattr_set_persona_gid_np(const posix_spawnattr_t *, gid_t);
static int persona(const posix_spawnattr_t *a, uid_t id, uint32_t flags) { (void)a; (void)id; (void)flags; return 0; }
static int user(const posix_spawnattr_t *a, uid_t id) { (void)a; (void)id; return 0; }
static int group(const posix_spawnattr_t *a, gid_t id) { (void)a; (void)id; return 0; }
#define INTERPOSE(new, old) __attribute__((used,section("__DATA,__interpose"))) static const struct { const void *replacement, *original; } pair_##new = { (const void *)new, (const void *)old }
INTERPOSE(persona, posix_spawnattr_set_persona_np);
INTERPOSE(user, posix_spawnattr_set_persona_uid_np);
INTERPOSE(group, posix_spawnattr_set_persona_gid_np);
