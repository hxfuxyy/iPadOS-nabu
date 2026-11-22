/* USB pull ABI v1. Include after the platform's fixed-width integer types.
 * Each writer owns complete 128-byte cache lines. Loader owns ask; XNU owns answer
 * and data. READY data is immutable until the loader publishes the next id.
 * Archive: "HKPULL1\n", then LE {u32 path bytes, u64 file bytes}, path, data;
 * a zero/zero record terminates it. Paths are relative, regular files only. */
#ifndef HAKIOS_PULL_H
#define HAKIOS_PULL_H
#define HK_PULL_MAGIC 0x314c4c55504b48ULL
#define HK_PULL_MAX (64u * 1024u * 1024u)
#define HK_PULL_CHUNK (64u * 1024u)
#define HK_PULL_PATH 512
#define HK_PULL_IDLE 0u
#define HK_PULL_WRITING 1u
#define HK_PULL_READY 2u
#define HK_PULL_ERROR 3u
#define HK_PULL_BEGIN 1u
#define HK_PULL_DATA 2u
#define HK_PULL_END 3u
#define HK_PULL_ABORT 4u
struct hk_pull_request { volatile uint32_t id; char path[HK_PULL_PATH]; };
struct hk_pull_answer { volatile uint32_t id, state, length, error; };
struct hk_pull_shared {
    uint64_t magic, buffer_pa;
    uint32_t capacity, version;
    struct hk_pull_request ask __attribute__((aligned(128)));
    struct hk_pull_answer answer __attribute__((aligned(128)));
};
_Static_assert(__builtin_offsetof(struct hk_pull_shared, ask) == 128, "pull request ABI");
_Static_assert(__builtin_offsetof(struct hk_pull_shared, answer) == 768, "pull answer ABI");
struct hk_pull_packet { uint32_t id, op, offset, length; };
/* Used by the loader and host tests; never stage stale, partial or oversized data. */
static inline int hk_pull_ready(const struct hk_pull_shared *s) {
    return s->magic == HK_PULL_MAGIC && s->version == 1 &&
        s->capacity == HK_PULL_MAX && s->answer.id == s->ask.id &&
        s->answer.state == HK_PULL_READY && s->answer.length >= 20 &&
        s->answer.length <= s->capacity;
}
static inline int hk_pull_room(uint32_t offset, uint32_t length) {
    return length <= HK_PULL_CHUNK && offset <= HK_PULL_MAX && length <= HK_PULL_MAX - offset;
}
#endif
