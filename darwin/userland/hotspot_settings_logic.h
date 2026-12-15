#ifndef HAKIOS_HOTSPOT_SETTINGS_LOGIC_H
#define HAKIOS_HOTSPOT_SETTINGS_LOGIC_H

#include <stdbool.h>
#include <stdint.h>

struct hotspot_mg_gate {
	uint64_t dev_seq;
	uint64_t last_is_sim_seq;
	bool saw_is_sim;
};

static inline void
hotspot_mg_on_current_device(struct hotspot_mg_gate *g)
{
	g->dev_seq++;
}

static inline void
hotspot_mg_on_is_simulator(struct hotspot_mg_gate *g)
{
	g->last_is_sim_seq = g->dev_seq;
	g->saw_is_sim = true;
}

static inline bool
hotspot_mg_allow_cellular_for_hotspot(const struct hotspot_mg_gate *g,
    bool in_swift_keypath, bool hotspot_available)
{
	if (!hotspot_available || !in_swift_keypath) {
		return false;
	}
	if (g->saw_is_sim && g->dev_seq == g->last_is_sim_seq + 1u) {
		return false;
	}
	return true;
}

struct hotspot_conf_stamp {
	int64_t sec;
	int64_t nsec;
	int64_t size;
	bool valid;
};

static inline bool
hotspot_conf_stamp_changed(struct hotspot_conf_stamp *prev,
    int64_t sec, int64_t nsec, int64_t size, bool force)
{
	bool changed = force || !prev->valid ||
	    prev->sec != sec || prev->nsec != nsec || prev->size != size;
	if (changed) {
		prev->sec = sec;
		prev->nsec = nsec;
		prev->size = size;
		prev->valid = true;
	}
	return changed;
}

#endif
