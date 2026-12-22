#ifndef HAKIOS_USB_UAC_H
#define HAKIOS_USB_UAC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define USB_UAC_DESC_CONFIG             0x02u
#define USB_UAC_DESC_INTERFACE          0x04u
#define USB_UAC_DESC_ENDPOINT           0x05u
#define USB_UAC_DESC_IAD                0x0bu
#define USB_UAC_DESC_CS_INTERFACE       0x24u
#define USB_UAC_DESC_CS_ENDPOINT        0x25u

#define USB_UAC_CLASS_AUDIO             0x01u
#define USB_UAC_SUBCLASS_AUDIOCONTROL   0x01u
#define USB_UAC_SUBCLASS_AUDIOSTREAMING 0x02u

#define USB_UAC_PROTO_UAC1              0x00u
#define USB_UAC_PROTO_UAC2              0x20u

#define USB_UAC_AC_HEADER               0x01u
#define USB_UAC_AC_INPUT_TERMINAL       0x02u
#define USB_UAC_AC_OUTPUT_TERMINAL      0x03u
#define USB_UAC_AC_MIXER_UNIT           0x04u
#define USB_UAC_AC_SELECTOR_UNIT        0x05u
#define USB_UAC_AC_FEATURE_UNIT         0x06u
#define USB_UAC_AC_CLOCK_SOURCE         0x0au
#define USB_UAC_AC_CLOCK_SELECTOR       0x0bu

#define USB_UAC_AS_GENERAL              0x01u
#define USB_UAC_AS_FORMAT_TYPE          0x02u
#define USB_UAC_EP_GENERAL              0x01u

#define USB_UAC_FORMAT_TYPE_I           0x01u
#define USB_UAC1_FORMAT_PCM             0x0001u
#define USB_UAC2_FORMAT_PCM             0x00000001u
#define USB_UAC_TERMINAL_USB_STREAMING  0x0101u

#define USB_UAC_EP_XFER_ISO             0x01u
#define USB_UAC_EP_USAGE_FEEDBACK       0x01u

#define USB_UAC_SYNC_NONE               0x00u
#define USB_UAC_SYNC_ASYNC              0x01u
#define USB_UAC_SYNC_ADAPTIVE           0x02u
#define USB_UAC_SYNC_SYNC               0x03u

#define USB_UAC1_REQ_SET_CUR            0x01u
#define USB_UAC1_REQ_GET_CUR            0x81u
#define USB_UAC1_REQ_GET_MIN            0x82u
#define USB_UAC1_REQ_GET_MAX            0x83u
#define USB_UAC2_REQ_CUR                0x01u
#define USB_UAC_CS_SAM_FREQ_CONTROL     0x01u
#define USB_UAC_FU_MUTE_CONTROL         0x01u
#define USB_UAC_FU_VOLUME_CONTROL       0x02u

#define USB_UAC_DEFAULT_RATE            48000u
#define USB_UAC_Q15_UNITY               32768u
#define USB_UAC_MAX_ENTITIES            16u

struct usb_uac_path_fu {
	uint8_t id;
	uint8_t mute_mask;
	uint8_t vol_mask;
};

struct usb_uac_selector {
	uint8_t id;
	uint8_t pin;
};

struct usb_uac_stream {
	uint8_t uac_ver;
	uint8_t ac_iface;
	uint8_t as_iface;
	uint8_t alt_setting;
	uint8_t clock_id;
	uint8_t fu_id;
	uint8_t ep_addr;
	uint16_t max_packet;
	uint8_t max_burst;
	uint8_t interval;
	uint8_t fb_ep_addr;
	uint16_t fb_max_packet;
	uint8_t fb_interval;
	uint8_t channels;
	uint8_t subslot_bytes;
	uint8_t bit_res;
	uint32_t rate;
	uint8_t sync_type;
	uint8_t synch_addr;
	bool ep_sample_rate_ctrl;
	bool is_input;
	bool fu_has_mute;
	bool fu_has_volume;
	uint8_t fu_mute_ch_mask;
	uint8_t fu_vol_ch_mask;
	uint8_t terminal_link;
	uint8_t output_terminal;
	uint8_t path_fu_count;
	struct usb_uac_path_fu path_fu[USB_UAC_MAX_ENTITIES];
	uint8_t selector_count;
	struct usb_uac_selector selectors[USB_UAC_MAX_ENTITIES];
};

struct usb_uac_device_streams {
	bool has_out;
	bool has_in;
	struct usb_uac_stream out;
	struct usb_uac_stream in;
};

struct usb_uac_setup_req {
	uint8_t bm_request_type;
	uint8_t b_request;
	uint16_t w_value;
	uint16_t w_index;
	uint16_t w_length;
	uint8_t data[4];
};

static inline struct usb_uac_setup_req
usb_uac_build_get_interface(uint8_t iface)
{
	return (struct usb_uac_setup_req){
		.bm_request_type = 0x81u,
		.b_request = 0x0au,
		.w_index = iface,
		.w_length = 1u,
	};
}

static inline struct usb_uac_setup_req
usb_uac_build_set_selector(const struct usb_uac_stream *stream,
    const struct usb_uac_selector *selector)
{
	return (struct usb_uac_setup_req){
		.bm_request_type = 0x21u,
		.b_request = USB_UAC1_REQ_SET_CUR,
		.w_value = stream->uac_ver == 1u ? 0u : 0x0100u,
		.w_index = (uint16_t)(((uint16_t)selector->id << 8) | stream->ac_iface),
		.w_length = 1u,
		.data = { selector->pin },
	};
}

static inline uint16_t
usb_uac_le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t
usb_uac_le24(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16);
}

static inline uint32_t
usb_uac_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	    ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

struct usb_uac_ac_state {
	bool found;
	uint8_t iface;
	uint8_t ver;
	uint8_t it_count;
	uint8_t it_id[USB_UAC_MAX_ENTITIES];
	uint16_t it_type[USB_UAC_MAX_ENTITIES];
	uint8_t it_csource[USB_UAC_MAX_ENTITIES];
	uint8_t ot_count;
	uint8_t ot_id[USB_UAC_MAX_ENTITIES];
	uint16_t ot_type[USB_UAC_MAX_ENTITIES];
	uint8_t ot_src[USB_UAC_MAX_ENTITIES];
	uint8_t ot_csource[USB_UAC_MAX_ENTITIES];
	uint8_t fu_count;
	uint8_t fu_id[USB_UAC_MAX_ENTITIES];
	uint8_t fu_src[USB_UAC_MAX_ENTITIES];
	bool fu_has_mute[USB_UAC_MAX_ENTITIES];
	bool fu_has_volume[USB_UAC_MAX_ENTITIES];
	uint8_t fu_mute_ch_mask[USB_UAC_MAX_ENTITIES];
	uint8_t fu_vol_ch_mask[USB_UAC_MAX_ENTITIES];
	uint8_t unit_count;
	const uint8_t *units[USB_UAC_MAX_ENTITIES];
	uint8_t cs_count;
	uint8_t cs_id[USB_UAC_MAX_ENTITIES];
	uint8_t csel_count;
	uint8_t csel_id[USB_UAC_MAX_ENTITIES];
	uint8_t csel_pin0[USB_UAC_MAX_ENTITIES];
};

struct usb_uac_as_cand {
	bool active;
	uint8_t ver;
	uint8_t iface;
	uint8_t alt;
	uint8_t terminal_link;
	bool has_general;
	bool is_pcm;
	bool has_format;
	bool has_rate;
	uint8_t channels;
	uint8_t subslot_bytes;
	uint8_t bit_res;
	uint32_t rate;
	bool has_ep;
	bool is_input;
	bool last_ep_was_data;
	uint8_t ep_addr;
	uint16_t max_packet;
	uint8_t max_burst;
	uint8_t interval;
	uint8_t synch_addr;
	uint8_t fb_ep_addr;
	uint16_t fb_max_packet;
	uint8_t fb_interval;
	uint8_t sync_type;
	bool ep_sample_rate_ctrl;
};

static inline uint8_t
usb_uac_resolve_clock(const struct usb_uac_ac_state *ac, uint8_t terminal_link, bool is_input)
{
	uint8_t cid = 0;

	if (is_input) {
		for (uint8_t i = 0; i < ac->ot_count; i++) {
			if (ac->ot_id[i] == terminal_link) {
				cid = ac->ot_csource[i];
				break;
			}
		}
		if (cid == 0) {
			for (uint8_t i = 0; i < ac->ot_count; i++) {
				if (ac->ot_type[i] == USB_UAC_TERMINAL_USB_STREAMING &&
				    ac->ot_csource[i] != 0) {
					cid = ac->ot_csource[i];
					break;
				}
			}
		}
	} else {
		for (uint8_t i = 0; i < ac->it_count; i++) {
			if (ac->it_id[i] == terminal_link) {
				cid = ac->it_csource[i];
				break;
			}
		}
		if (cid == 0) {
			for (uint8_t i = 0; i < ac->it_count; i++) {
				if (ac->it_type[i] == USB_UAC_TERMINAL_USB_STREAMING &&
				    ac->it_csource[i] != 0) {
					cid = ac->it_csource[i];
					break;
				}
			}
		}
	}
	for (uint8_t i = 0; i < ac->csel_count; i++) {
		if (ac->csel_id[i] == cid && ac->csel_pin0[i] != 0) {
			cid = ac->csel_pin0[i];
			break;
		}
	}
	if (cid == 0 && ac->cs_count > 0) {
		cid = ac->cs_id[0];
	}
	return cid;
}

static inline int
usb_uac_find_fu(const struct usb_uac_ac_state *ac, uint8_t id)
{
	for (uint8_t i = 0; i < ac->fu_count; i++) {
		if (ac->fu_id[i] == id)
			return i;
	}
	return -1;
}

static inline const uint8_t *
usb_uac_find_unit(const struct usb_uac_ac_state *ac, uint8_t id)
{
	for (uint8_t i = 0; i < ac->unit_count; i++) {
		if (ac->units[i][3] == id)
			return ac->units[i];
	}
	return NULL;
}

static inline bool
usb_uac_speaker_path(const struct usb_uac_ac_state *ac, uint8_t terminal,
    uint8_t output_idx, struct usb_uac_stream *stream)
{
	uint8_t parent[256] = {0};
	uint8_t pin[256] = {0};
	uint8_t queue[256];
	uint16_t head = 0, tail = 0;
	uint8_t output = ac->ot_id[output_idx];
	if (terminal == 0u || output == 0u)
		return false;
	parent[output] = output;
	queue[tail++] = output;
	while (head < tail && parent[terminal] == 0u) {
		uint8_t id = queue[head++];
		const uint8_t *sources;
		uint8_t count;
		int fu = usb_uac_find_fu(ac, id);
		const uint8_t *unit = usb_uac_find_unit(ac, id);
		if (id == output) {
			sources = &ac->ot_src[output_idx];
			count = 1u;
		} else if (fu >= 0) {
			sources = &ac->fu_src[fu];
			count = 1u;
		} else if (unit != NULL) {
			sources = unit + 5u;
			count = unit[4];
		} else {
			continue;
		}
		for (uint8_t i = 0; i < count; i++) {
			uint8_t src = sources[i];
			if (src == 0u || parent[src] != 0u)
				continue;
			parent[src] = id;
			pin[src] = i + 1u;
			queue[tail++] = src;
		}
	}
	if (parent[terminal] == 0u)
		return false;

	stream->output_terminal = output;
	for (uint8_t src = terminal; src != output; src = parent[src]) {
		uint8_t id = parent[src];
		int fu = usb_uac_find_fu(ac, id);
		const uint8_t *unit = usb_uac_find_unit(ac, id);
		if (fu >= 0) {
			struct usb_uac_path_fu *path = &stream->path_fu[stream->path_fu_count++];
			path->id = id;
			path->mute_mask = ac->fu_mute_ch_mask[fu];
			path->vol_mask = ac->fu_vol_ch_mask[fu];
		} else if (unit != NULL && unit[2] == USB_UAC_AC_SELECTOR_UNIT &&
		    (ac->ver == 1u || (unit[5u + unit[4]] & 3u) == 3u)) {
			stream->selectors[stream->selector_count++] =
			    (struct usb_uac_selector){ id, pin[src] };
		}
	}
	return true;
}

static inline int
usb_uac_resolve_fu_idx(const struct usb_uac_ac_state *ac, struct usb_uac_stream *stream)
{
	uint8_t terminal = stream->terminal_link;
	if (stream->is_input) {
		for (uint8_t i = 0; i < ac->ot_count; i++) {
			if (ac->ot_id[i] == terminal)
				return usb_uac_find_fu(ac, ac->ot_src[i]);
		}
		return -1;
	}
	bool streaming = false;
	for (uint8_t i = 0; i < ac->it_count; i++) {
		if (ac->it_id[i] == terminal && ac->it_type[i] == USB_UAC_TERMINAL_USB_STREAMING)
			streaming = true;
	}
	if (!streaming)
		return -1;
	for (unsigned pass = 0; pass < 2u; pass++) {
		for (uint8_t i = 0; i < ac->ot_count; i++) {
			uint16_t type = ac->ot_type[i];
			bool speaker = (type & 0xff00u) == 0x0300u || type == 0x0402u;
			if (type == USB_UAC_TERMINAL_USB_STREAMING || speaker != (pass == 0u))
				continue;
			if (usb_uac_speaker_path(ac, terminal, i, stream)) {
				if (stream->path_fu_count == 0u)
					return -1;
				return usb_uac_find_fu(ac, stream->path_fu[stream->path_fu_count - 1u].id);
			}
		}
	}
	return -1;
}

static inline unsigned
usb_uac_score_candidate(const struct usb_uac_as_cand *c, uint8_t clock_id, uint32_t target_rate)
{
	unsigned score = 0;

	if (!c->active || !c->has_general || !c->is_pcm || !c->has_format ||
	    !c->has_rate || !c->has_ep) {
		return 0;
	}
	if ((c->channels != 1u && c->channels != 2u) || c->rate != target_rate) {
		return 0;
	}
	if (c->subslot_bytes < 2u || c->subslot_bytes > 4u) {
		return 0;
	}
	if ((c->bit_res != 16u && c->bit_res != 24u && c->bit_res != 32u) ||
	    c->bit_res > (uint8_t)(c->subslot_bytes * 8u)) {
		return 0;
	}
	if (c->ep_addr == 0u) {
		return 0;
	}
	if (c->max_packet < (uint16_t)((uint16_t)c->channels * c->subslot_bytes)) {
		return 0;
	}
	if (c->ver == 2u && clock_id == 0u) {
		return 0;
	}

	if (c->is_input) {
		score += c->channels == 1u ? 10u : 5u;
	} else {
		score += c->channels == 2u ? 10u : 0u;
	}
	if (c->subslot_bytes == 2u && c->bit_res == 16u) {
		score += 30u;
	} else if (c->subslot_bytes == 4u) {
		score += 20u;
	} else {
		score += 15u;
	}
	if (c->ver == 2u) {
		score += 5u;
	}
	if (c->sync_type == USB_UAC_SYNC_ADAPTIVE || c->sync_type == USB_UAC_SYNC_ASYNC) {
		score += 2u;
	}
	return score;
}

static inline void
usb_uac_commit_candidate(const struct usb_uac_ac_state *ac, const struct usb_uac_as_cand *c,
    uint32_t target_rate, struct usb_uac_stream *best_out, unsigned *best_out_score,
    struct usb_uac_stream *best_in, unsigned *best_in_score)
{
	uint8_t clock_id = c->ver == 2u ? usb_uac_resolve_clock(ac, c->terminal_link, c->is_input) : 0u;
	unsigned score = usb_uac_score_candidate(c, clock_id, target_rate);
	struct usb_uac_stream *best = c->is_input ? best_in : best_out;
	unsigned *best_score = c->is_input ? best_in_score : best_out_score;

	if (best == NULL || best_score == NULL || score <= *best_score) {
		return;
	}
	*best_score = score;
	*best = (struct usb_uac_stream){
		.uac_ver = c->ver,
		.ac_iface = ac->found ? ac->iface : 0u,
		.as_iface = c->iface,
		.alt_setting = c->alt,
		.clock_id = clock_id,
		.terminal_link = c->terminal_link,
		.ep_addr = c->ep_addr,
		.max_packet = c->max_packet,
		.max_burst = c->max_burst,
		.interval = c->interval,
		.fb_ep_addr = c->fb_ep_addr,
		.fb_max_packet = c->fb_max_packet,
		.fb_interval = c->fb_interval,
		.channels = c->channels,
		.subslot_bytes = c->subslot_bytes,
		.bit_res = c->bit_res,
		.rate = c->rate,
		.sync_type = c->sync_type,
		.synch_addr = c->synch_addr,
		.ep_sample_rate_ctrl = c->ep_sample_rate_ctrl,
		.is_input = c->is_input,
	};
	int fu_idx = usb_uac_resolve_fu_idx(ac, best);
	if (fu_idx >= 0) {
		best->fu_id = ac->fu_id[fu_idx];
		best->fu_has_mute = ac->fu_has_mute[fu_idx];
		best->fu_has_volume = ac->fu_has_volume[fu_idx];
		best->fu_mute_ch_mask = ac->fu_mute_ch_mask[fu_idx];
		best->fu_vol_ch_mask = ac->fu_vol_ch_mask[fu_idx];
	}
}

static inline void
usb_uac_parse_fu_controls(const uint8_t *desc, uint8_t dlen, uint8_t ver,
    bool *has_mute, bool *has_vol, uint8_t *mute_mask, uint8_t *vol_mask)
{
	*has_mute = false;
	*has_vol = false;
	*mute_mask = 0u;
	*vol_mask = 0u;

	if (ver == 1u) {
		if (dlen < 7u) {
			return;
		}
		uint8_t bcs = desc[5u];
		if (bcs == 0u || bcs > 4u || dlen < (uint8_t)(6u + bcs)) {
			return;
		}
		size_t avail = (size_t)(dlen - 6u) > 1u ? (size_t)(dlen - 7u) : (size_t)(dlen - 6u);
		size_t nch = avail / bcs;
		if (nch == 0u) {
			nch = 1u;
		}
		if (nch > 8u) {
			nch = 8u;
		}
		for (size_t ch = 0; ch < nch && 6u + (ch + 1u) * bcs <= dlen; ch++) {
			uint32_t bits = 0;
			for (uint8_t b = 0; b < bcs; b++) {
				bits |= (uint32_t)desc[6u + ch * bcs + b] << (8u * b);
			}
			if ((bits & 0x01u) != 0u) {
				*has_mute = true;
				*mute_mask |= (uint8_t)(1u << ch);
			}
			if ((bits & 0x02u) != 0u) {
				*has_vol = true;
				*vol_mask |= (uint8_t)(1u << ch);
			}
		}
	} else if (ver == 2u) {
		if (dlen < 9u) {
			return;
		}
		size_t nch = (size_t)(dlen - 6u) / 4u;
		if (nch > 8u) {
			nch = 8u;
		}
		for (size_t ch = 0; ch < nch && 5u + (ch + 1u) * 4u <= dlen; ch++) {
			uint32_t bits = usb_uac_le32(desc + 5u + ch * 4u);
			if ((bits & 0x03u) == 0x03u) {
				*has_mute = true;
				*mute_mask |= (uint8_t)(1u << ch);
			}
			if (((bits >> 2) & 0x03u) == 0x03u) {
				*has_vol = true;
				*vol_mask |= (uint8_t)(1u << ch);
			}
		}
	}
}

static inline bool
usb_uac_parse_config_full(const uint8_t *buf, size_t len, uint32_t target_rate,
    struct usb_uac_device_streams *out)
{
	if (buf == NULL || out == NULL || len < 9u || target_rate == 0u) {
		return false;
	}
	memset(out, 0, sizeof(*out));

	size_t limit = len;
	if (buf[1] == USB_UAC_DESC_CONFIG) {
		uint16_t total = usb_uac_le16(buf + 2);
		if (total >= 9u && total < limit) {
			limit = total;
		}
	}

	struct usb_uac_ac_state ac;
	struct usb_uac_as_cand cand;
	struct usb_uac_stream best_out, best_in;
	unsigned best_out_score = 0, best_in_score = 0;
	bool in_ac = false;
	uint8_t iad_ver = 0;
	uint8_t iad_first = 0, iad_count = 0;

	memset(&ac, 0, sizeof(ac));
	memset(&cand, 0, sizeof(cand));
	memset(&best_out, 0, sizeof(best_out));
	memset(&best_in, 0, sizeof(best_in));

	size_t off = 0;
	while (off + 2u <= limit) {
		uint8_t dlen = buf[off];
		uint8_t dtype = buf[off + 1u];
		if (dlen < 2u || off + dlen > limit) {
			break;
		}

		if (dtype == USB_UAC_DESC_IAD && dlen >= 8u) {
			if (buf[off + 4u] == USB_UAC_CLASS_AUDIO &&
			    (buf[off + 6u] == USB_UAC_PROTO_UAC1 || buf[off + 6u] == USB_UAC_PROTO_UAC2)) {
				iad_first = buf[off + 2u];
				iad_count = buf[off + 3u];
				iad_ver = buf[off + 6u] == USB_UAC_PROTO_UAC2 ? 2u : 1u;
			}
		} else if (dtype == USB_UAC_DESC_INTERFACE && dlen >= 9u) {
			usb_uac_commit_candidate(&ac, &cand, target_rate,
			    &best_out, &best_out_score, &best_in, &best_in_score);
			memset(&cand, 0, sizeof(cand));
			in_ac = false;

			uint8_t iface_num = buf[off + 2u];
			uint8_t alt = buf[off + 3u];
			uint8_t num_eps = buf[off + 4u];
			uint8_t cls = buf[off + 5u];
			uint8_t sub = buf[off + 6u];
			uint8_t proto = buf[off + 7u];

			if (cls == USB_UAC_CLASS_AUDIO &&
			    (proto == USB_UAC_PROTO_UAC1 || proto == USB_UAC_PROTO_UAC2)) {
				uint8_t ver = proto == USB_UAC_PROTO_UAC2 ? 2u : 1u;
				if (iad_count > 0u && iface_num >= iad_first &&
				    iface_num < (uint8_t)(iad_first + iad_count) && iad_ver != 0u) {
					ver = iad_ver;
				}
				if (sub == USB_UAC_SUBCLASS_AUDIOCONTROL) {
					in_ac = true;
					memset(&ac, 0, sizeof(ac));
					ac.found = true;
					ac.iface = iface_num;
					ac.ver = ver;
				} else if (sub == USB_UAC_SUBCLASS_AUDIOSTREAMING && num_eps > 0u) {
					cand.active = true;
					cand.ver = ver;
					cand.iface = iface_num;
					cand.alt = alt;
				}
			}
		} else if (dtype == USB_UAC_DESC_CS_INTERFACE && dlen >= 3u) {
			uint8_t subtype = buf[off + 2u];
			if (in_ac) {
				if (subtype == USB_UAC_AC_INPUT_TERMINAL) {
					if (ac.ver == 1u && dlen >= 12u &&
					    ac.it_count < USB_UAC_MAX_ENTITIES) {
						ac.it_id[ac.it_count] = buf[off + 3u];
						ac.it_type[ac.it_count] = usb_uac_le16(buf + off + 4u);
						ac.it_csource[ac.it_count] = 0u;
						ac.it_count++;
					} else if (ac.ver == 2u && dlen >= 17u &&
					    ac.it_count < USB_UAC_MAX_ENTITIES) {
						ac.it_id[ac.it_count] = buf[off + 3u];
						ac.it_type[ac.it_count] = usb_uac_le16(buf + off + 4u);
						ac.it_csource[ac.it_count] = buf[off + 7u];
						ac.it_count++;
					}
				} else if (subtype == USB_UAC_AC_OUTPUT_TERMINAL) {
					if (ac.ver == 1u && dlen >= 9u &&
					    ac.ot_count < USB_UAC_MAX_ENTITIES) {
						ac.ot_id[ac.ot_count] = buf[off + 3u];
						ac.ot_type[ac.ot_count] = usb_uac_le16(buf + off + 4u);
						ac.ot_src[ac.ot_count] = buf[off + 7u];
						ac.ot_csource[ac.ot_count] = 0u;
						ac.ot_count++;
					} else if (ac.ver == 2u && dlen >= 12u &&
					    ac.ot_count < USB_UAC_MAX_ENTITIES) {
						ac.ot_id[ac.ot_count] = buf[off + 3u];
						ac.ot_type[ac.ot_count] = usb_uac_le16(buf + off + 4u);
						ac.ot_src[ac.ot_count] = buf[off + 7u];
						ac.ot_csource[ac.ot_count] = buf[off + 8u];
						ac.ot_count++;
					}
				} else if ((subtype == USB_UAC_AC_SELECTOR_UNIT ||
				    subtype == USB_UAC_AC_MIXER_UNIT) && dlen >= 6u &&
				    buf[off + 4u] > 0u &&
				    (size_t)buf[off + 4u] + (ac.ver == 2u ? 7u : 6u) <= dlen &&
				    ac.unit_count < USB_UAC_MAX_ENTITIES) {
					ac.units[ac.unit_count++] = buf + off;
				} else if (subtype == USB_UAC_AC_FEATURE_UNIT && dlen >= 6u &&
				    ac.fu_count < USB_UAC_MAX_ENTITIES) {
					uint8_t idx = ac.fu_count++;
					ac.fu_id[idx] = buf[off + 3u];
					ac.fu_src[idx] = buf[off + 4u];
					usb_uac_parse_fu_controls(buf + off, dlen, ac.ver,
					    &ac.fu_has_mute[idx], &ac.fu_has_volume[idx],
					    &ac.fu_mute_ch_mask[idx], &ac.fu_vol_ch_mask[idx]);
				} else if (ac.ver == 2u && subtype == USB_UAC_AC_CLOCK_SOURCE &&
				    dlen >= 8u && ac.cs_count < USB_UAC_MAX_ENTITIES) {
					ac.cs_id[ac.cs_count++] = buf[off + 3u];
				} else if (ac.ver == 2u && subtype == USB_UAC_AC_CLOCK_SELECTOR &&
				    dlen >= 7u && buf[off + 4u] >= 1u &&
				    ac.csel_count < USB_UAC_MAX_ENTITIES) {
					ac.csel_id[ac.csel_count] = buf[off + 3u];
					ac.csel_pin0[ac.csel_count] = buf[off + 5u];
					ac.csel_count++;
				}
			} else if (cand.active) {
				if (subtype == USB_UAC_AS_GENERAL) {
					if (cand.ver == 1u && dlen >= 7u) {
						cand.has_general = true;
						cand.terminal_link = buf[off + 3u];
						cand.is_pcm =
						    usb_uac_le16(buf + off + 5u) == USB_UAC1_FORMAT_PCM;
					} else if (cand.ver == 2u && dlen >= 16u) {
						cand.has_general = true;
						cand.terminal_link = buf[off + 3u];
						cand.is_pcm =
						    buf[off + 5u] == USB_UAC_FORMAT_TYPE_I &&
						    (usb_uac_le32(buf + off + 6u) & USB_UAC2_FORMAT_PCM) != 0u;
						cand.channels = buf[off + 10u];
					}
				} else if (subtype == USB_UAC_AS_FORMAT_TYPE) {
					if (cand.ver == 1u && dlen >= 8u &&
					    buf[off + 3u] == USB_UAC_FORMAT_TYPE_I) {
						cand.has_format = true;
						cand.channels = buf[off + 4u];
						cand.subslot_bytes = buf[off + 5u];
						cand.bit_res = buf[off + 6u];
						uint8_t freq_type = buf[off + 7u];
						if (freq_type == 0u && dlen >= 14u) {
							uint32_t lo = usb_uac_le24(buf + off + 8u);
							uint32_t hi = usb_uac_le24(buf + off + 11u);
							if (target_rate >= lo && target_rate <= hi) {
								cand.has_rate = true;
								cand.rate = target_rate;
							}
						} else if (freq_type > 0u) {
							size_t max_n = (size_t)(dlen - 8u) / 3u;
							size_t n = freq_type < max_n ? freq_type : max_n;
							for (size_t i = 0; i < n; i++) {
								uint32_t f = usb_uac_le24(buf + off + 8u + i * 3u);
								if (f == target_rate) {
									cand.has_rate = true;
									cand.rate = target_rate;
									break;
								}
							}
						}
					} else if (cand.ver == 2u && dlen >= 6u &&
					    buf[off + 3u] == USB_UAC_FORMAT_TYPE_I) {
						cand.has_format = true;
						cand.subslot_bytes = buf[off + 4u];
						cand.bit_res = buf[off + 5u];
						cand.has_rate = true;
						cand.rate = target_rate;
					}
				}
			}
		} else if (dtype == USB_UAC_DESC_ENDPOINT && dlen >= 7u && cand.active) {
			uint8_t ep_addr = buf[off + 2u];
			uint8_t attr = buf[off + 3u];
			uint8_t xfer = attr & 0x03u;
			uint8_t usage = (attr >> 4) & 0x03u;
			uint16_t wmps = usb_uac_le16(buf + off + 4u);
			uint16_t mps = wmps & 0x07ffu;
			uint8_t burst = (uint8_t)((wmps >> 11) & 0x03u);
			uint8_t interval = buf[off + 6u];
			uint8_t synch = dlen >= 9u ? buf[off + 8u] : 0u;
			cand.last_ep_was_data = false;
			if (xfer == USB_UAC_EP_XFER_ISO) {
				uint8_t refresh = dlen >= 9u ? buf[off + 7u] : 0u;
				if (!cand.has_ep && usage != USB_UAC_EP_USAGE_FEEDBACK) {
					cand.has_ep = true;
					cand.is_input = (ep_addr & 0x80u) != 0u;
					cand.last_ep_was_data = true;
					cand.ep_addr = ep_addr;
					cand.max_packet = mps;
					cand.max_burst = burst;
					cand.interval = interval;
					cand.synch_addr = synch;
					cand.sync_type = (attr >> 2) & 0x03u;
				} else if ((ep_addr & 0x80u) != 0u && cand.fb_ep_addr == 0u &&
				    (usage == USB_UAC_EP_USAGE_FEEDBACK ||
				    (cand.has_ep && !cand.is_input &&
				    cand.synch_addr != 0u && ep_addr == cand.synch_addr))) {
					cand.fb_ep_addr = ep_addr;
					cand.fb_max_packet = mps;
					cand.fb_interval = interval != 0u ? interval : refresh;
				}
			}
		} else if (dtype == USB_UAC_DESC_CS_ENDPOINT && dlen >= 7u &&
		    cand.active && cand.last_ep_was_data) {
			if (buf[off + 2u] == USB_UAC_EP_GENERAL && cand.ver == 1u) {
				cand.ep_sample_rate_ctrl = (buf[off + 3u] & 0x01u) != 0u;
			}
		}

		off += dlen;
	}

	usb_uac_commit_candidate(&ac, &cand, target_rate,
	    &best_out, &best_out_score, &best_in, &best_in_score);
	if (best_out_score > 0u) {
		out->has_out = true;
		out->out = best_out;
	}
	if (best_in_score > 0u) {
		out->has_in = true;
		out->in = best_in;
	}
	return out->has_out || out->has_in;
}

static inline bool
usb_uac_parse_config_rate(const uint8_t *buf, size_t len, uint32_t target_rate,
    struct usb_uac_stream *out)
{
	struct usb_uac_device_streams devs;

	if (out == NULL || !usb_uac_parse_config_full(buf, len, target_rate, &devs) || !devs.has_out) {
		return false;
	}
	*out = devs.out;
	return true;
}

static inline bool
usb_uac_parse_config(const uint8_t *buf, size_t len, struct usb_uac_stream *out)
{
	return usb_uac_parse_config_rate(buf, len, USB_UAC_DEFAULT_RATE, out);
}

static inline bool
usb_uac_build_set_rate(const struct usb_uac_stream *stream, uint32_t rate,
    struct usb_uac_setup_req *out)
{
	if (stream == NULL || out == NULL || rate == 0u) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	if (stream->uac_ver == 1u) {
		if (stream->ep_addr == 0u || rate > 0xffffffu) {
			return false;
		}
		out->bm_request_type = 0x22u;
		out->b_request = USB_UAC1_REQ_SET_CUR;
		out->w_value = (uint16_t)((uint16_t)USB_UAC_CS_SAM_FREQ_CONTROL << 8);
		out->w_index = stream->ep_addr;
		out->w_length = 3u;
		out->data[0] = (uint8_t)(rate & 0xffu);
		out->data[1] = (uint8_t)((rate >> 8) & 0xffu);
		out->data[2] = (uint8_t)((rate >> 16) & 0xffu);
		return true;
	}
	if (stream->uac_ver == 2u) {
		if (stream->clock_id == 0u) {
			return false;
		}
		out->bm_request_type = 0x21u;
		out->b_request = USB_UAC2_REQ_CUR;
		out->w_value = (uint16_t)((uint16_t)USB_UAC_CS_SAM_FREQ_CONTROL << 8);
		out->w_index = (uint16_t)(((uint16_t)stream->clock_id << 8) | stream->ac_iface);
		out->w_length = 4u;
		out->data[0] = (uint8_t)(rate & 0xffu);
		out->data[1] = (uint8_t)((rate >> 8) & 0xffu);
		out->data[2] = (uint8_t)((rate >> 16) & 0xffu);
		out->data[3] = (uint8_t)((rate >> 24) & 0xffu);
		return true;
	}
	return false;
}

static inline bool
usb_uac_build_set_mute_ch(const struct usb_uac_stream *stream, uint8_t channel, bool muted,
    struct usb_uac_setup_req *out)
{
	if (stream == NULL || out == NULL || stream->fu_id == 0u ||
	    (stream->uac_ver != 1u && stream->uac_ver != 2u)) {
		return false;
	}
	memset(out, 0, sizeof(*out));
	out->bm_request_type = 0x21u;
	out->b_request = stream->uac_ver == 1u ? USB_UAC1_REQ_SET_CUR : USB_UAC2_REQ_CUR;
	out->w_value = (uint16_t)(((uint16_t)USB_UAC_FU_MUTE_CONTROL << 8) | channel);
	out->w_index = (uint16_t)(((uint16_t)stream->fu_id << 8) | stream->ac_iface);
	out->w_length = 1u;
	out->data[0] = muted ? 1u : 0u;
	return true;
}

static inline bool
usb_uac_build_set_mute(const struct usb_uac_stream *stream, bool muted,
    struct usb_uac_setup_req *out)
{
	return usb_uac_build_set_mute_ch(stream, 0u, muted, out);
}

static inline int16_t
usb_uac_below_eighth_to_uac_db(uint32_t below_eighth_db, bool muted)
{
	if (muted || below_eighth_db >= 720u) {
		return (int16_t)0x8000;
	}
	int32_t q8 = -(int32_t)(below_eighth_db * 32u);
	if (q8 < -32767) {
		q8 = -32767;
	}
	return (int16_t)q8;
}

static inline bool
usb_uac_build_set_volume(const struct usb_uac_stream *stream, uint8_t channel, int16_t vol_q8_db,
    struct usb_uac_setup_req *out)
{
	if (stream == NULL || out == NULL || stream->fu_id == 0u ||
	    (stream->uac_ver != 1u && stream->uac_ver != 2u)) {
		return false;
	}
	uint16_t raw = (uint16_t)vol_q8_db;
	memset(out, 0, sizeof(*out));
	out->bm_request_type = 0x21u;
	out->b_request = stream->uac_ver == 1u ? USB_UAC1_REQ_SET_CUR : USB_UAC2_REQ_CUR;
	out->w_value = (uint16_t)(((uint16_t)USB_UAC_FU_VOLUME_CONTROL << 8) | channel);
	out->w_index = (uint16_t)(((uint16_t)stream->fu_id << 8) | stream->ac_iface);
	out->w_length = 2u;
	out->data[0] = (uint8_t)(raw & 0xffu);
	out->data[1] = (uint8_t)((raw >> 8) & 0xffu);
	return true;
}

static inline uint32_t
usb_uac_packet_frames(const struct usb_uac_stream *stream, uint8_t xhci_interval)
{
	if (stream == NULL || stream->rate == 0u || stream->channels == 0u ||
	    stream->subslot_bytes == 0u || stream->max_packet == 0u) {
		return 0u;
	}
	uint32_t frame_bytes = (uint32_t)stream->channels * (uint32_t)stream->subslot_bytes;
	uint32_t max_frames = (uint32_t)stream->max_packet / frame_bytes;
	if (max_frames == 0u) {
		return 0u;
	}
	if (xhci_interval > 10u) {
		xhci_interval = 10u;
	}
	uint32_t uframes = 1u << xhci_interval;
	uint32_t frames = (stream->rate * uframes) / 8000u;
	if (frames == 0u) {
		frames = 1u;
	}
	if (frames > max_frames) {
		frames = max_frames;
	}
	return frames;
}

static inline uint32_t
usb_uac_nominal_frames_q16(uint32_t rate, uint8_t xhci_interval)
{
	if (rate == 0u) {
		return 0u;
	}
	if (xhci_interval > 10u) {
		xhci_interval = 10u;
	}
	uint64_t uframes = 1ull << xhci_interval;
	return (uint32_t)((((uint64_t)rate * uframes) << 16) / 8000ull);
}

static inline bool
usb_uac_parse_feedback_q16(const uint8_t *buf, size_t len, bool is_high_speed,
    uint32_t rate, uint8_t xhci_interval, uint32_t *out_frames_q16)
{
	if (buf == NULL || out_frames_q16 == NULL || rate == 0u) {
		return false;
	}
	if (xhci_interval > 10u) {
		xhci_interval = 10u;
	}
	uint32_t nom = usb_uac_nominal_frames_q16(rate, xhci_interval);
	if (nom == 0u) {
		return false;
	}
	uint32_t lo = nom - (nom / 10u);
	uint32_t hi = nom + (nom / 10u);
	uint32_t cand = 0u;

	if (is_high_speed) {
		if (len < 4u) {
			return false;
		}
		uint64_t raw = usb_uac_le32(buf);
		uint64_t scaled = raw << xhci_interval;
		if (scaled > 0xffffffffull) {
			return false;
		}
		cand = (uint32_t)scaled;
	} else {
		if (len < 3u) {
			return false;
		}
		uint64_t raw = usb_uac_le24(buf);
		uint8_t frame_shift = xhci_interval >= 3u ? (uint8_t)(xhci_interval - 3u) : 0u;
		uint64_t q16 = (raw << 2) << frame_shift;
		if (q16 >= lo && q16 <= hi) {
			cand = (uint32_t)q16;
		} else {
			uint64_t q10 = (raw << 6) << frame_shift;
			if (q10 >= lo && q10 <= hi) {
				cand = (uint32_t)q10;
			} else {
				return false;
			}
		}
	}
	if (cand < lo || cand > hi) {
		return false;
	}
	*out_frames_q16 = cand;
	return true;
}

static inline bool
usb_uac_implicit_feedback_q16(const struct usb_uac_stream *out, const struct usb_uac_stream *in,
    size_t in_bytes, uint8_t out_interval, uint8_t in_interval, uint32_t *rate_q16)
{
	if (out->sync_type != USB_UAC_SYNC_ASYNC || out->synch_addr == 0u ||
	    out->synch_addr != in->ep_addr || out->rate != in->rate ||
	    in->channels == 0u || in->subslot_bytes == 0u ||
	    out_interval > 10u || in_interval > 10u) {
		return false;
	}
	uint32_t frame_bytes = (uint32_t)in->channels * in->subslot_bytes;
	if (in_bytes == 0u || in_bytes % frame_bytes != 0u) {
		return false;
	}
	uint64_t measured = ((uint64_t)(in_bytes / frame_bytes) << (16u + out_interval)) >> in_interval;
	uint32_t nominal = usb_uac_nominal_frames_q16(out->rate, out_interval);
	if (measured < nominal - nominal / 10u || measured > nominal + nominal / 10u) {
		return false;
	}
	*rate_q16 = (uint32_t)(((uint64_t)*rate_q16 * 7u + measured) / 8u);
	return true;
}

static inline uint32_t
usb_uac_next_packet_frames(uint32_t rate_q16, uint32_t *accum_q16, uint32_t max_frames)
{
	if (rate_q16 == 0u || accum_q16 == NULL || max_frames == 0u) {
		return 0u;
	}
	uint64_t sum = (uint64_t)*accum_q16 + (uint64_t)rate_q16;
	uint32_t frames = (uint32_t)(sum >> 16);
	*accum_q16 = (uint32_t)(sum & 0xffffu);
	if (frames == 0u) {
		frames = 1u;
	}
	if (frames > max_frames) {
		frames = max_frames;
	}
	return frames;
}

static inline uint32_t
usb_uac_target_inflight(uint8_t xhci_interval, uint32_t max_slots)
{
	if (max_slots == 0u) {
		return 0u;
	}
	if (xhci_interval > 10u) {
		xhci_interval = 10u;
	}
	uint32_t uframes = 1u << xhci_interval;
	uint32_t pkts = 128u / uframes;
	if (pkts < 4u) {
		pkts = 4u;
	}
	if (pkts > max_slots) {
		pkts = max_slots;
	}
	return pkts;
}

static inline uint16_t
usb_uac_db_eighth_to_q15(uint32_t below_eighth_db, bool muted)
{
	static const uint16_t fine_q15[48] = {
		32768u, 32300u, 31838u, 31383u, 30935u, 30493u, 30057u, 29628u,
		29205u, 28787u, 28376u, 27970u, 27571u, 27177u, 26789u, 26406u,
		26029u, 25657u, 25290u, 24929u, 24573u, 24222u, 23876u, 23535u,
		23198u, 22867u, 22540u, 22218u, 21901u, 21588u, 21279u, 20975u,
		20675u, 20380u, 20089u, 19802u, 19519u, 19240u, 18965u, 18694u,
		18427u, 18164u, 17904u, 17648u, 17396u, 17148u, 16903u, 16661u,
	};

	if (muted || below_eighth_db >= 720u) {
		return 0u;
	}
	uint32_t shifts = below_eighth_db / 48u;
	uint32_t rem = below_eighth_db % 48u;
	return (uint16_t)(fine_q15[rem] >> shifts);
}

static inline size_t
usb_uac_convert_pcm(const int16_t *src, size_t frames, uint8_t channels,
    uint8_t subslot_bytes, uint16_t gain_q15, uint8_t *dst, size_t dst_cap)
{
	if (src == NULL || dst == NULL || channels == 0u ||
	    (subslot_bytes != 2u && subslot_bytes != 3u && subslot_bytes != 4u)) {
		return 0u;
	}
	if (frames == 0u) {
		return 0u;
	}
	size_t samples = frames * (size_t)channels;
	size_t out_bytes = samples * (size_t)subslot_bytes;
	if (out_bytes > dst_cap) {
		return 0u;
	}
	if (gain_q15 > USB_UAC_Q15_UNITY) {
		gain_q15 = USB_UAC_Q15_UNITY;
	}
	if (gain_q15 == 0u) {
		memset(dst, 0, out_bytes);
		return out_bytes;
	}

	uint8_t *p = dst;
	if (subslot_bytes == 2u) {
		for (size_t i = 0; i < samples; i++) {
			int32_t v = src[i];
			if (gain_q15 < USB_UAC_Q15_UNITY) {
				int32_t prod = v * (int32_t)gain_q15;
				v = prod >= 0 ? (prod + 16384) / 32768 : (prod - 16384) / 32768;
			}
			uint16_t u = (uint16_t)(int16_t)v;
			p[0] = (uint8_t)(u & 0xffu);
			p[1] = (uint8_t)((u >> 8) & 0xffu);
			p += 2;
		}
	} else if (subslot_bytes == 3u) {
		for (size_t i = 0; i < samples; i++) {
			int64_t v = (int64_t)src[i] * (int64_t)gain_q15;
			int32_t s24 = (int32_t)(v / 128);
			if (s24 > 8388607) {
				s24 = 8388607;
			} else if (s24 < -8388608) {
				s24 = -8388608;
			}
			uint32_t u = (uint32_t)s24 & 0xffffffu;
			p[0] = (uint8_t)(u & 0xffu);
			p[1] = (uint8_t)((u >> 8) & 0xffu);
			p[2] = (uint8_t)((u >> 16) & 0xffu);
			p += 3;
		}
	} else {
		for (size_t i = 0; i < samples; i++) {
			int64_t v = (int64_t)src[i] * (int64_t)gain_q15 * 2;
			uint32_t u = (uint32_t)(int32_t)v;
			p[0] = (uint8_t)(u & 0xffu);
			p[1] = (uint8_t)((u >> 8) & 0xffu);
			p[2] = (uint8_t)((u >> 16) & 0xffu);
			p[3] = (uint8_t)((u >> 24) & 0xffu);
			p += 4;
		}
	}

	return out_bytes;
}

static inline size_t
usb_uac_convert_pcm_in(const uint8_t *src, size_t src_bytes, uint8_t channels,
    uint8_t subslot_bytes, int16_t *dst_mono, size_t max_frames)
{
	if (src == NULL || dst_mono == NULL || (channels != 1u && channels != 2u) ||
	    (subslot_bytes != 2u && subslot_bytes != 3u && subslot_bytes != 4u)) {
		return 0u;
	}
	size_t frame_bytes = (size_t)channels * (size_t)subslot_bytes;
	size_t frames = src_bytes / frame_bytes;
	if (frames > max_frames) {
		frames = max_frames;
	}
	for (size_t i = 0; i < frames; i++) {
		int32_t sum = 0;
		for (uint8_t ch = 0; ch < channels; ch++) {
			const uint8_t *p = src + i * frame_bytes + (size_t)ch * subslot_bytes;
			int16_t s = 0;
			if (subslot_bytes == 2u) {
				s = (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
			} else if (subslot_bytes == 3u) {
				s = (int16_t)((uint16_t)p[1] | ((uint16_t)p[2] << 8));
			} else {
				s = (int16_t)((uint16_t)p[2] | ((uint16_t)p[3] << 8));
			}
			sum += s;
		}
		dst_mono[i] = (int16_t)(sum / (int32_t)channels);
	}
	return frames;
}

#endif /* HAKIOS_USB_UAC_H */
