/*
 * Virtual HID sensor services for Darwin's motion stack (locationd / CoreMotion):
 *   - Accelerometer: Apple vendor page 0xff00, usage 0x03 (g, Darwin axes)
 *   - Gyroscope:     Apple vendor page 0xff00, usage 0x09 (rad/s, Darwin axes)
 *   - Compass:       Apple vendor page 0xff00, usage 0x06 (uT, Darwin axes)
 *
 * Samples are published by the kernel SLPI driver via hw.sensors.{hid,motion,gyro,compass,sample,mag}.
 * Included from inject26.c and inject.c after make_service_kept(), say(), and the HID declarations.
 */
#ifndef HAKIOS_HID_SENSORS_H
#define HAKIOS_HID_SENSORS_H

#define SENSOR_KERNEL_MS        40      /* SLPI 25 Hz stream period */
#define SENSOR_LOOK_MS          40      /* polling cadence in backboardd */
#define SENSOR_WAIT_S           90      /* wait for SLPI bring-up after backboardd starts */
#define SENSOR_NOT_CONFIGURED   0xffffffffLL

#define HID_PAGE_APPLE_VENDOR   0xff00
#define HID_USAGE_ACCELEROMETER 0x03
#define HID_USAGE_COMPASS       0x06
#define HID_USAGE_GYRO          0x09

typedef IOHIDEventRef (*sensor_vec3_event_fn)(CFAllocatorRef allocator, uint64_t time,
    double x, double y, double z, uint32_t options);

struct sensor_feed {
	uint32_t seen;
	bool sent;
	uint64_t sent_us;
};

static inline long long
sensor_interval(long long asked)
{
	return asked < 0 || asked >= SENSOR_NOT_CONFIGURED ? -1 : asked;
}

static inline bool
sensor_feed_take(struct sensor_feed *f, uint32_t number, uint64_t time_us, long long asked)
{
	long long interval = sensor_interval(asked);

	if (number == 0 || number == f->seen) {
		return false;
	}
	f->seen = number;
	if (interval == 0) {
		return false;
	}
	if (interval > 0 && f->sent && time_us - f->sent_us + SENSOR_KERNEL_MS * 1000 / 2 < (uint64_t)interval) {
		return false;
	}
	f->sent = true;
	f->sent_us = time_us;
	return true;
}

static int
sensor_kernel_number(const char *name)
{
	int value = 0;
	size_t size = sizeof(value);

	if (sysctlbyname(name, &value, &size, NULL, 0) != 0 || size != sizeof(value)) {
		return -1;
	}
	return value;
}

static bool
sensor_read_sample(uint32_t *seq, uint64_t *time, int accel[3], int gyro[3], bool want_gyro)
{
	char text[128];
	size_t size = sizeof(text) - 1;
	unsigned long long t = 0;
	int a[3] = { 0 }, g[3] = { 0 };

	if (sysctlbyname("hw.sensors.sample", text, &size, NULL, 0) != 0) {
		return false;
	}
	text[size < sizeof(text) ? size : sizeof(text) - 1] = '\0';
	int n = sscanf(text, "%u %llu %d %d %d %d %d %d", seq, &t, &a[0], &a[1], &a[2], &g[0], &g[1], &g[2]);
	if (want_gyro ? (n < 8) : (n < 5)) {
		return false;
	}
	*time = (uint64_t)t;
	if (accel != NULL) {
		accel[0] = a[0];
		accel[1] = a[1];
		accel[2] = a[2];
	}
	if (gyro != NULL) {
		gyro[0] = g[0];
		gyro[1] = g[1];
		gyro[2] = g[2];
	}
	return true;
}

static bool
sensor_read_mag(uint32_t *seq, uint64_t *time, int mag[3])
{
	char text[96];
	size_t size = sizeof(text) - 1;
	unsigned long long t = 0;

	if (sysctlbyname("hw.sensors.mag", text, &size, NULL, 0) != 0) {
		return false;
	}
	text[size < sizeof(text) ? size : sizeof(text) - 1] = '\0';
	if (sscanf(text, "%u %llu %d %d %d", seq, &t, &mag[0], &mag[1], &mag[2]) != 5) {
		return false;
	}
	*time = (uint64_t)t;
	return true;
}

static bool
sensor_dispatch_vec3(IOHIDServiceClientRef service, sensor_vec3_event_fn fn, uint64_t time, const int milli[3])
{
	IOHIDEventRef event = fn(NULL, time, milli[0] / 1000.0, milli[1] / 1000.0, milli[2] / 1000.0, 0);

	if (event == NULL) {
		return false;
	}
	IOHIDEventSetIntegerValue(event, FIELD_IS_BUILT_IN, 1);
	IOHIDVirtualServiceClientDispatchEvent(service, event);
	CFRelease(event);
	return true;
}

struct sensor_worker_cfg {
	IOHIDEventSystemClientRef client;
	const char *name;
	const char *product;
	const char *flag_sysctl;
	const char *symbol;
	int usage;
	int kind; /* 0 = accel, 1 = gyro, 2 = compass */
};

static void *
sensor_worker_thread(void *arg)
{
	struct sensor_worker_cfg *cfg = (struct sensor_worker_cfg *)arg;
	mach_timebase_info_data_t base;
	struct sensor_feed feed = { 0 };
	struct service *kept = NULL;
	IOHIDServiceClientRef service;
	sensor_vec3_event_fn create_fn;
	long long said = -2;
	unsigned sent = 0;
	bool failed = false;

	mach_timebase_info(&base);
	for (int waited = 0; sensor_kernel_number("hw.sensors.hid") != 1 ||
	    sensor_kernel_number(cfg->flag_sysctl) != 1; sleep(1)) {
		if (++waited > SENSOR_WAIT_S) {
			say("hakios: %s: kernel %s unavailable after %d s\n", cfg->name, cfg->flag_sysctl, SENSOR_WAIT_S);
			free(cfg);
			return NULL;
		}
	}
	create_fn = (sensor_vec3_event_fn)dlsym(RTLD_DEFAULT, cfg->symbol);
	if (create_fn == NULL) {
		say("hakios: %s: %s not found in IOKit\n", cfg->name, cfg->symbol);
		free(cfg);
		return NULL;
	}
	service = make_service_kept(cfg->client, cfg->product, HID_PAGE_APPLE_VENDOR, cfg->usage, false, &kept);
	say("hakios: %s: service %p (page %#x, usage %#x)\n", cfg->name, (void *)service,
	    HID_PAGE_APPLE_VENDOR, cfg->usage);
	if (service == NULL || kept == NULL) {
		free(cfg);
		return NULL;
	}
	while (sensor_kernel_number("hw.sensors.hid") == 1 && sensor_kernel_number(cfg->flag_sysctl) == 1) {
		long long asked = kept->report_interval;
		uint32_t seq = 0;
		uint64_t t = 0;
		int vec[3] = { 0 };
		bool ok = false;

		if (asked != said) {
			say("hakios: %s: ReportInterval=%lld us\n", cfg->name, asked);
			said = asked;
		}
		if (sensor_interval(asked) != 0) {
			if (cfg->kind == 0) {
				ok = sensor_read_sample(&seq, &t, vec, NULL, false);
			} else if (cfg->kind == 1) {
				ok = sensor_read_sample(&seq, &t, NULL, vec, true);
			} else {
				ok = sensor_read_mag(&seq, &t, vec);
			}
			if (ok && sensor_feed_take(&feed, seq, t * base.numer / base.denom / 1000, asked)) {
				if (sensor_dispatch_vec3(service, create_fn, t, vec)) {
					if (sent++ == 0) {
						say("hakios: %s: first sample sent (%d, %d, %d)\n",
						    cfg->name, vec[0], vec[1], vec[2]);
					}
				} else if (!failed) {
					say("hakios: %s: failed to create HID event\n", cfg->name);
					failed = true;
				}
			}
		}
		usleep(SENSOR_LOOK_MS * 1000);
	}
	say("hakios: %s: stopped (%u sent)\n", cfg->name, sent);
	free(cfg);
	return NULL;
}

static void
sensor_spawn(IOHIDEventSystemClientRef client, const char *name, const char *product,
    const char *flag_sysctl, const char *symbol, int usage, int kind)
{
	pthread_t thread;
	struct sensor_worker_cfg *cfg;

	if (sensor_kernel_number(flag_sysctl) < 0) {
		return;
	}
	cfg = (struct sensor_worker_cfg *)calloc(1, sizeof(*cfg));
	if (cfg == NULL) {
		return;
	}
	cfg->client = client;
	cfg->name = name;
	cfg->product = product;
	cfg->flag_sysctl = flag_sysctl;
	cfg->symbol = symbol;
	cfg->usage = usage;
	cfg->kind = kind;
	if (pthread_create(&thread, NULL, sensor_worker_thread, cfg) == 0) {
		pthread_detach(thread);
	} else {
		free(cfg);
	}
}

static void
sensors_hid_start(IOHIDEventSystemClientRef client)
{
	sensor_spawn(client, "motion", "HakiOS accelerometer", "hw.sensors.motion",
	    "IOHIDEventCreateAccelerometerEvent", HID_USAGE_ACCELEROMETER, 0);
	sensor_spawn(client, "gyro", "HakiOS gyroscope", "hw.sensors.gyro",
	    "IOHIDEventCreateGyroEvent", HID_USAGE_GYRO, 1);
	sensor_spawn(client, "compass", "HakiOS compass", "hw.sensors.compass",
	    "IOHIDEventCreateCompassEvent", HID_USAGE_COMPASS, 2);
}

#endif /* HAKIOS_HID_SENSORS_H */
