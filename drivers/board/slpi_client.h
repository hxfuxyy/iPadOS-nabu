/* Private to slpi.c. SEE transactions, sensor selection, and display consumers. */
enum { SENSOR_ACCEL, SENSOR_GYRO, SENSOR_MAG, SENSOR_ALS, SENSOR_COUNT };

struct sensor_stream {
	const char *name, *alias;
	struct see_suid uid;
	uint64_t timestamp;
	int32_t latest[3];
	bool requested, configured, sample, other_event;
	struct see_stream_power power;
};

static struct sensor_stream sensors[SENSOR_COUNT] = {
	[SENSOR_ACCEL] = { .name = "accel" },
	[SENSOR_GYRO] = { .name = "gyro" },
	[SENSOR_MAG] = { .name = "mag", .alias = "magn" },
	[SENSOR_ALS] = { .name = "ambient_light", .alias = "light" },
};
static uint16_t see_txn;
static bool reply_received, consumers_active;
static unsigned bad_see_packets;
static struct see_qmi reply;
static struct sensor_rotation orientation = { .candidate = -1, .published = -1 };
static volatile int sensors_hid, sensors_motion, sensors_gyro, sensors_compass;
static volatile uint32_t sample_seq, mag_seq;
static volatile uint64_t sample_time, mag_time;
static volatile int32_t sample_accel[3], sample_gyro[3], sample_mag[3];

SYSCTL_NODE(_hw, OID_AUTO, sensors, CTLFLAG_RD | CTLFLAG_LOCKED, 0, "SLPI motion sensors");
SYSCTL_INT(_hw_sensors, OID_AUTO, hid, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(int *, &sensors_hid), 0,
    "SLPI sensors available to Darwin HID");
SYSCTL_INT(_hw_sensors, OID_AUTO, motion, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(int *, &sensors_motion), 0,
    "accelerometer samples available");
SYSCTL_INT(_hw_sensors, OID_AUTO, gyro, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(int *, &sensors_gyro), 0,
    "gyroscope rates available");
SYSCTL_INT(_hw_sensors, OID_AUTO, compass, CTLFLAG_RD | CTLFLAG_LOCKED, __DEVOLATILE(int *, &sensors_compass), 0,
    "magnetometer samples available");

static int
sysctl_sensors_sample SYSCTL_HANDLER_ARGS
{
	char text[128];
	uint32_t seq;
	uint64_t t;
	int32_t ax, ay, az, gx, gy, gz;
	int has_gyro;

	if (!sensors_motion) {
		return SYSCTL_OUT(req, "0 0 0 0 0", 10);
	}
	seq = sample_seq;
	t = sample_time;
	ax = sample_accel[0];
	ay = sample_accel[1];
	az = sample_accel[2];
	has_gyro = sensors_gyro;
	gx = sample_gyro[0];
	gy = sample_gyro[1];
	gz = sample_gyro[2];
	int len;
	if (has_gyro) {
		len = snprintf(text, sizeof(text), "%u %llu %d %d %d %d %d %d",
		    seq, (unsigned long long)t, ax, ay, az, gx, gy, gz);
	} else {
		len = snprintf(text, sizeof(text), "%u %llu %d %d %d",
		    seq, (unsigned long long)t, ax, ay, az);
	}
	if (len < 0) {
		return EINVAL;
	}
	if ((size_t)len >= sizeof(text)) {
		len = (int)sizeof(text) - 1;
	}
	return SYSCTL_OUT(req, text, (size_t)len + 1);
}

static int
sysctl_sensors_mag SYSCTL_HANDLER_ARGS
{
	char text[96];

	if (!sensors_compass) {
		return SYSCTL_OUT(req, "0 0 0 0 0", 10);
	}
	int len = snprintf(text, sizeof(text), "%u %llu %d %d %d",
	    mag_seq, (unsigned long long)mag_time, sample_mag[0], sample_mag[1], sample_mag[2]);
	if (len < 0) {
		return EINVAL;
	}
	if ((size_t)len >= sizeof(text)) {
		len = (int)sizeof(text) - 1;
	}
	return SYSCTL_OUT(req, text, (size_t)len + 1);
}

SYSCTL_PROC(_hw_sensors, OID_AUTO, sample, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, sysctl_sensors_sample, "A", "latest accel (milli-g) and gyro (milli-rad/s)");
SYSCTL_PROC(_hw_sensors, OID_AUTO, mag, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED,
    NULL, 0, sysctl_sensors_mag, "A", "latest magnetometer sample (milli-uT)");

static bool
have_suid(struct see_suid uid)
{
	return uid.high || uid.low;
}

static bool
lookup_name(struct see_bytes field, const char *name)
{
	if (!name) {
		return false;
	}
	size_t len = strlen(name);
	return (field.size == len || (field.size == len + 1 && field.data[len] == 0)) &&
	       memcmp(field.data, name, len) == 0;
}

static void
apply_sample(unsigned sensor, uint64_t timestamp, const int32_t value[3], bool first)
{
	if (sensor == SENSOR_ACCEL) {
		for (unsigned k = 0; k < 3; k++) {
			sample_accel[k] = -(int32_t)((int64_t)value[k] * 1000 / 9807);
		}
		sample_time = mach_absolute_time();
		sample_seq++;
		sensors_motion = 1;
		sensors_hid = 1;
		if (rotate) {
			int next = sensor_rotation_sample(&orientation, timestamp, value);
			if (next >= 0) {
				hakios_orientation_set(next);
				hakios_say("SLPI: 5 orientation=%d (accel %d,%d,%d in mm/s^2)\n",
				    next, value[0], value[1], value[2]);
			}
		}
	} else if (sensor == SENSOR_GYRO) {
		for (unsigned k = 0; k < 3; k++) {
			sample_gyro[k] = value[k];
		}
		sample_time = mach_absolute_time();
		sample_seq++;
		sensors_gyro = 1;
		sensors_hid = 1;
	} else if (sensor == SENSOR_MAG) {
		for (unsigned k = 0; k < 3; k++) {
			sample_mag[k] = value[k];
		}
		mag_time = mach_absolute_time();
		mag_seq++;
		sensors_compass = 1;
		sensors_hid = 1;
	} else if (sensor == SENSOR_ALS && als_auto) {
		hakios_als_report((uint32_t)value[0], "slpi");
		if (first) {
			hakios_say("SLPI: 5 backlight ALS source=slpi, %d millilux\n", value[0]);
		}
	}
}

static bool
sensor_event(__unused void *context, struct see_suid uid, uint32_t id, uint64_t timestamp, struct see_bytes payload)
{
	if (id == SEE_SUID_EVENT && see_suid_equal(uid, see_lookup_suid)) {
		struct see_suid found;
		struct see_bytes name;
		if (!see_parse_lookup(payload, &name, &found)) {
			return false;
		}
		for (unsigned i = 0; i < SENSOR_COUNT; i++) {
			struct sensor_stream *sensor = &sensors[i];
			if (!have_suid(sensor->uid) && have_suid(found) &&
			    (lookup_name(name, sensor->name) || lookup_name(name, sensor->alias))) {
				sensor->uid = found;
				hakios_say("SLPI: 3 %s SUID %016llx:%016llx\n", sensor->name,
				    (unsigned long long)found.high, (unsigned long long)found.low);
			}
		}
		return true;
	}
	for (unsigned i = 0; i < SENSOR_COUNT; i++) {
		struct sensor_stream *sensor = &sensors[i];
		if (!sensor->requested || !see_suid_equal(uid, sensor->uid) ||
		    (sensor->sample && timestamp <= sensor->timestamp)) {
			continue;
		}
		if (id != SEE_SAMPLE_EVENT) {
			if (!sensor->sample && !sensor->other_event) {
				sensor->other_event = true;
				hakios_say("SLPI: 4 first %s non-sample SEE event id=%u\n", sensor->name, id);
			}
			return true;
		}
		uint32_t bits[3];
		int32_t value[3] = { 0 };
		unsigned n = i == SENSOR_ALS ? 1 : 3;
		if (!see_parse_sample(payload, bits, n)) {
			return false;
		}
		for (unsigned axis = 0; axis < n; axis++) {
			if (!see_scale_sample(bits[axis], &value[axis])) {
				return false;
			}
		}
		if (i == SENSOR_ALS && value[0] < 0) {
			return false;
		}
		bool first = !sensor->sample;
		sensor->sample = true;
		sensor->timestamp = timestamp;
		memcpy(sensor->latest, value, sizeof(sensor->latest));
		if (first) {
			hakios_say("SLPI: 4 first %s sample %d,%d,%d (milli-units; tick=%llu)\n",
			    sensor->name, value[0], value[1], value[2], (unsigned long long)timestamp);
		}
		if (consumers_active && sensor->configured) {
			apply_sample(i, timestamp, value, first);
		}
		break;
	}
	return true;
}

static void
see_receive(const uint8_t *data, uint32_t size)
{
	struct see_qmi packet;
	if (see_parse_qmi((struct see_bytes){ data, size }, &packet)) {
		if (packet.type == 2) {
			if (packet.txn == see_txn) {
				reply = packet;
				reply_received = true;
			}
			return;
		}
		if (see_events(packet.report, sensor_event, NULL)) {
			return;
		}
	}
	if (bad_see_packets++ < 5) {
		hakios_say("SLPI: 3/4 malformed SEE packet (%u bytes)\n", size);
	}
}

static bool
see_exchange(unsigned stage, const char *name, const uint8_t *data, size_t length)
{
	reply_received = false;
	if (!length || !qrtr_send(QRTR_DATA, SLPI_QRTR_PORT, see_node, see_port, data, (uint32_t)length)) {
		return false;
	}
	uint64_t until = now_us() + 2000000;
	while (now_us() < until && slpi_poll() && !reply_received) {
		sleep_ms(2);
	}
	if (!reply_received) {
		hakios_say("SLPI: %u %s QMI response timeout (txn=%u)\n", stage, name, see_txn);
		return false;
	}
	hakios_say("SLPI: %u %s QMI result=%u error=%u SEE result=%u\n", stage, name,
	    reply.result, reply.error, reply.sensor_result);
	return !link.broken && !see_departed && !reply.result && !reply.error && !reply.sensor_result;
}

static bool
see_discover(void)
{
	const struct qrtr_control lookup = { QRTR_NEW_LOOKUP, { SEE_SERVICE } };
	uint64_t until = now_us() + 20000000;

	hakios_say("SLPI: 3 looking for SEE service 400\n");
	if (!see_port) {
		qrtr_send(QRTR_NEW_LOOKUP, QRTR_CONTROL, qrtr_node, QRTR_CONTROL, &lookup, sizeof(lookup));
	}
	while (!see_port && now_us() < until && slpi_poll()) {
		sleep_ms(10);
	}
	if (!see_port) {
		hakios_say("SLPI: 3 SEE service 400 absent after 20 s (sensor PD/registry may be unavailable)\n");
		return false;
	}
	for (unsigned i = 0; i < SENSOR_COUNT; i++) {
		const char *names[] = { sensors[i].name, sensors[i].alias };
		for (unsigned j = 0; j < 2 && names[j] && !have_suid(sensors[i].uid); j++) {
			uint8_t packet[SEE_PACKET_MAX];
			size_t length = see_lookup(packet, ++see_txn, names[j]);
			see_exchange(3, names[j], packet, length);
			if (link.broken || see_departed) {
				return false;
			}
		}
	}

	until = now_us() + 60000000;
	while (now_us() < until && slpi_poll()) {
		unsigned count = 0;
		for (unsigned i = 0; i < SENSOR_COUNT; i++) {
			count += have_suid(sensors[i].uid);
		}
		if (count == SENSOR_COUNT) {
			return true;
		}

		sleep_ms(2);
	}
	for (unsigned i = 0; i < SENSOR_COUNT; i++) {
		if (!have_suid(sensors[i].uid)) {
			hakios_say("SLPI: 3 no %s SUID\n", sensors[i].name);
		}
	}
	return !link.broken && !see_departed &&
	       (have_suid(sensors[SENSOR_ACCEL].uid) || have_suid(sensors[SENSOR_ALS].uid));
}

static bool
see_start_streams(void)
{
	const unsigned stream_ids[] = { SENSOR_ACCEL, SENSOR_GYRO, SENSOR_MAG, SENSOR_ALS };

	hakios_say("SLPI: 4 requesting accel/gyro/mag 25 Hz and ALS on-change streams\n");
	for (unsigned i = 0; i < sizeof(stream_ids) / sizeof(stream_ids[0]); i++) {
		unsigned id = stream_ids[i];
		struct sensor_stream *sensor = &sensors[id];
		if (have_suid(sensor->uid)) {
			uint8_t packet[SEE_PACKET_MAX];
			size_t length = see_config(packet, ++see_txn, sensor->uid, id == SENSOR_ALS);
			sensor->requested = true;
			sensor->configured = see_exchange(4, sensor->name, packet, length);
			sensor->requested = sensor->configured;
			if (link.broken || see_departed) {
				return false;
			}
		}
	}
	uint64_t until = now_us() + 5000000;
	while (now_us() < until && slpi_poll()) {
		if ((!sensors[SENSOR_ACCEL].configured || sensors[SENSOR_ACCEL].sample) &&
		    (!sensors[SENSOR_GYRO].configured || sensors[SENSOR_GYRO].sample) &&
		    (!sensors[SENSOR_MAG].configured || sensors[SENSOR_MAG].sample) &&
		    (!sensors[SENSOR_ALS].configured || sensors[SENSOR_ALS].sample)) {
			break;
		}
		sleep_ms(5);
	}
	for (unsigned i = 0; i < sizeof(stream_ids) / sizeof(stream_ids[0]); i++) {
		const struct sensor_stream *sensor = &sensors[stream_ids[i]];
		if (sensor->configured && !sensor->sample) {
			hakios_say("SLPI: 4 %s config accepted, no usable sample within 5 s\n", sensor->name);
		}
	}
	return !link.broken && !see_departed && (sensors[SENSOR_ACCEL].configured || sensors[SENSOR_ALS].configured);
}

static void
see_start_consumers(void)
{
	hakios_say("SLPI: 5 consumers: orientation %s, backlight ALS %s, gyro=%d, mag=%d\n",
	    rotate ? "enabled" : "requires rotate=1", als_auto ? "enabled" : "requires als_auto=1",
	    sensors[SENSOR_GYRO].configured ? 1 : 0, sensors[SENSOR_MAG].configured ? 1 : 0);
	consumers_active = true;
	for (unsigned i = 0; i < SENSOR_COUNT; i++) {
		const struct sensor_stream *sensor = &sensors[i];
		if (sensor->configured && sensor->sample) {
			apply_sample(i, sensor->timestamp, sensor->latest, true);
		}
	}
}

static bool
see_set_streams_paused(bool paused)
{
	const unsigned stream_ids[] = { SENSOR_ACCEL, SENSOR_GYRO, SENSOR_MAG, SENSOR_ALS };
	unsigned changed = 0;
	uint64_t now = now_us();

	for (unsigned i = 0; i < sizeof(stream_ids) / sizeof(stream_ids[0]); i++) {
		unsigned id = stream_ids[i];
		struct sensor_stream *sensor = &sensors[id];
		if (hakios_display_dark() != paused) break;
		if (!sensor->configured || !have_suid(sensor->uid) || !see_power_due(&sensor->power, paused, now)) {
			continue;
		}
		uint8_t packet[SEE_PACKET_MAX];
		size_t length = paused ? see_disable(packet, ++see_txn, sensor->uid) :
		    see_config(packet, ++see_txn, sensor->uid, id == SENSOR_ALS);
		bool ok = see_exchange(paused ? 6 : 7, sensor->name, packet, length);
		see_power_result(&sensor->power, paused, ok, now_us());
		if (ok) {
			changed++;
		}
		if (link.broken || see_departed) {
			return false;
		}
	}
	if (changed) hakios_say("sleep_key: SLPI %s %u sensor streams\n", paused ? "paused" : "resumed", changed);
	return true;
}
