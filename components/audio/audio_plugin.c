#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFPlugInCOM.h>
#include <CoreAudioTypes/CoreAudioTypes.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <sys/ioctl.h>
#include <mach/mach.h>
#include <mach/mach_time.h>
#include <os/lock.h>
#include <pthread.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../userland/userland/src/board/audio.h"
#include "audio_zero_stamp.h"
#include "audio_usb_objects.h"
#include "mic_beam_delay.h"

/* ---- the AudioServerPlugIn interface (macOS: CoreAudio/AudioServerPlugIn.h, AudioHardwareBase.h) ---- */

typedef UInt32 AudioObjectID;
typedef struct {
	UInt32 mSelector, mScope, mElement;
} AudioObjectPropertyAddress;
typedef struct {
	AudioStreamBasicDescription mFormat;
	AudioValueRange mSampleRateRange;
} AudioStreamRangedDescription;
typedef struct {
	UInt32 mClientID;
	pid_t mProcessID;
	Boolean mIsNativeEndian;
	CFStringRef mBundleID;
} AudioServerPlugInClientInfo;
typedef struct {
	UInt64 mIOCycleCounter;
	UInt32 mNominalIOBufferFrameSize;
	AudioTimeStamp mCurrentTime, mInputTime, mOutputTime;
	Float64 mMasterHostTicksPerFrame, mDeviceHostTicksPerFrame;
} AudioServerPlugInIOCycleInfo;

typedef struct AudioServerPlugInHostInterface AudioServerPlugInHostInterface;
typedef const AudioServerPlugInHostInterface *AudioServerPlugInHostRef;
struct AudioServerPlugInHostInterface {
	OSStatus (*PropertiesChanged)(AudioServerPlugInHostRef, AudioObjectID, UInt32, const AudioObjectPropertyAddress *);
	OSStatus (*CopyFromStorage)(AudioServerPlugInHostRef, CFStringRef, CFPropertyListRef *);
	OSStatus (*WriteToStorage)(AudioServerPlugInHostRef, CFStringRef, CFPropertyListRef);
	OSStatus (*DeleteFromStorage)(AudioServerPlugInHostRef, CFStringRef);
	OSStatus (*RequestDeviceConfigurationChange)(AudioServerPlugInHostRef, AudioObjectID, UInt64, void *);
};

typedef struct AudioServerPlugInDriverInterface AudioServerPlugInDriverInterface;
typedef AudioServerPlugInDriverInterface **AudioServerPlugInDriverRef;
struct AudioServerPlugInDriverInterface {
	void *_reserved;
	HRESULT (*QueryInterface)(void *, REFIID, LPVOID *);
	ULONG (*AddRef)(void *);
	ULONG (*Release)(void *);
	OSStatus (*Initialize)(AudioServerPlugInDriverRef, AudioServerPlugInHostRef);
	OSStatus (*CreateDevice)(AudioServerPlugInDriverRef, CFDictionaryRef, const AudioServerPlugInClientInfo *, AudioObjectID *);
	OSStatus (*DestroyDevice)(AudioServerPlugInDriverRef, AudioObjectID);
	OSStatus (*AddDeviceClient)(AudioServerPlugInDriverRef, AudioObjectID, const AudioServerPlugInClientInfo *);
	OSStatus (*RemoveDeviceClient)(AudioServerPlugInDriverRef, AudioObjectID, const AudioServerPlugInClientInfo *);
	OSStatus (*PerformDeviceConfigurationChange)(AudioServerPlugInDriverRef, AudioObjectID, UInt64, void *);
	OSStatus (*AbortDeviceConfigurationChange)(AudioServerPlugInDriverRef, AudioObjectID, UInt64, void *);
	Boolean (*HasProperty)(AudioServerPlugInDriverRef, AudioObjectID, pid_t, const AudioObjectPropertyAddress *);
	OSStatus (*IsPropertySettable)(AudioServerPlugInDriverRef, AudioObjectID, pid_t, const AudioObjectPropertyAddress *, Boolean *);
	OSStatus (*GetPropertyDataSize)(AudioServerPlugInDriverRef, AudioObjectID, pid_t, const AudioObjectPropertyAddress *, UInt32,
	    const void *, UInt32 *);
	OSStatus (*GetPropertyData)(AudioServerPlugInDriverRef, AudioObjectID, pid_t, const AudioObjectPropertyAddress *, UInt32,
	    const void *, UInt32, UInt32 *, void *);
	OSStatus (*SetPropertyData)(AudioServerPlugInDriverRef, AudioObjectID, pid_t, const AudioObjectPropertyAddress *, UInt32,
	    const void *, UInt32, const void *);
	OSStatus (*StartIO)(AudioServerPlugInDriverRef, AudioObjectID, UInt32);
	OSStatus (*StopIO)(AudioServerPlugInDriverRef, AudioObjectID, UInt32);
	OSStatus (*GetZeroTimeStamp)(AudioServerPlugInDriverRef, AudioObjectID, UInt32, Float64 *, UInt64 *, UInt64 *);
	OSStatus (*WillDoIOOperation)(AudioServerPlugInDriverRef, AudioObjectID, UInt32, UInt32, Boolean *, Boolean *);
	OSStatus (*BeginIOOperation)(AudioServerPlugInDriverRef, AudioObjectID, UInt32, UInt32, UInt32,
	    const AudioServerPlugInIOCycleInfo *);
	OSStatus (*DoIOOperation)(AudioServerPlugInDriverRef, AudioObjectID, AudioObjectID, UInt32, UInt32, UInt32,
	    const AudioServerPlugInIOCycleInfo *, void *, void *);
	OSStatus (*EndIOOperation)(AudioServerPlugInDriverRef, AudioObjectID, UInt32, UInt32, UInt32,
	    const AudioServerPlugInIOCycleInfo *);
};

#define kAudioServerPlugInTypeUUID CFUUIDGetConstantUUIDWithBytes(NULL, 0x44, 0x3A, 0xBA, 0xB8, 0xE7, 0xB3, 0x49, 0x1A, \
	    0xB9, 0x85, 0xBE, 0xB9, 0x18, 0x70, 0x30, 0xDB)
#define kAudioServerPlugInDriverInterfaceUUID CFUUIDGetConstantUUIDWithBytes(NULL, 0xEE, 0xA5, 0x77, 0x3D, 0xCC, 0x43, \
	    0x49, 0xF1, 0x8E, 0x00, 0x8F, 0x96, 0xE7, 0xD2, 0x3B, 0x17)

enum {
	kAudioHardwareUnknownPropertyError = 'who?', kAudioHardwareBadPropertySizeError = '!siz',
	kAudioHardwareNotRunningError = 'stop', kAudioHardwareIllegalOperationError = 'nope', kAudioHardwareBadObjectError = '!obj',
	kAudioHardwareUnsupportedOperationError = 'unop', kAudioDeviceUnsupportedFormatError = '!dat',

	kAudioObjectPropertyScopeGlobal = 'glob', kAudioObjectPropertyScopeInput = 'inpt', kAudioObjectPropertyScopeOutput = 'outp',

	kAudioObjectClassID = 'aobj', kAudioPlugInClassID = 'aplg', kAudioDeviceClassID = 'adev', kAudioStreamClassID = 'astr',

	kAudioObjectPropertyBaseClass = 'bcls', kAudioObjectPropertyClass = 'clas', kAudioObjectPropertyOwner = 'stdv',
	kAudioObjectPropertyName = 'lnam', kAudioObjectPropertyManufacturer = 'lmak', kAudioObjectPropertyOwnedObjects = 'ownd',

	kAudioPlugInPropertyBoxList = 'box#', kAudioPlugInPropertyTranslateUIDToBox = 'uidb',
	kAudioPlugInPropertyClockDeviceList = 'clk#',
	kAudioPlugInPropertyDeviceList = 'dev#', kAudioPlugInPropertyTranslateUIDToDevice = 'uidd',
	kAudioPlugInPropertyResourceBundle = 'rsrc',

	kAudioDevicePropertyDeviceUID = 'uid ', kAudioDevicePropertyModelUID = 'muid', kAudioDevicePropertyTransportType = 'tran',
	kAudioDevicePropertyRelatedDevices = 'akin', kAudioDevicePropertyClockDomain = 'clkd',
	kAudioDevicePropertyDeviceIsAlive = 'livn', kAudioDevicePropertyDeviceIsRunning = 'goin',
	kAudioDevicePropertyDeviceCanBeDefaultDevice = 'dflt', kAudioDevicePropertyDeviceCanBeDefaultSystemDevice = 'sflt',
	kAudioDevicePropertyLatency = 'ltnc', kAudioDevicePropertyStreams = 'stm#', kAudioObjectPropertyControlList = 'ctrl',
	kAudioDevicePropertySafetyOffset = 'saft', kAudioDevicePropertyNominalSampleRate = 'nsrt',
	kAudioDevicePropertyAvailableNominalSampleRates = 'nsr#', kAudioDevicePropertyIsHidden = 'hidn',
	kAudioDevicePropertyPreferredChannelsForStereo = 'dch2', kAudioDevicePropertyPreferredChannelLayout = 'srnd',
	kAudioDevicePropertyZeroTimeStampPeriod = 'ring', kAudioDevicePropertyClockAlgorithm = 'clok',
	kAudioDevicePropertyClockIsStable = 'cstb', kAudioDeviceClockAlgorithmSimpleIIR = 'iirf',
	kAudioDevicePropertyAllowsAutoRoute = 'auto', DEVICE_ROUTE_OVERRIDE = 'drte',
	kAudioDevicePropertyDataSource = 'ssrc', kAudioDevicePropertyDataSources = 'ssc#',
	kAudioObjectPropertyCustomPropertyInfoList = 'cust',
	kAudioSelectorControlClassID = 'slct', kAudioDataSourceControlClassID = 'dsrc',
	kAudioSelectorControlPropertyCurrentItem = 'scci', kAudioSelectorControlPropertyAvailableItems = 'scai',
	kAudioSelectorControlPropertyItemName = 'scin', kAudioSelectorControlPropertyItemKind = 'clkk',

	kAudioStreamPropertyIsActive = 'sact', kAudioStreamPropertyDirection = 'sdir', kAudioStreamPropertyTerminalType = 'term',
	kAudioStreamPropertyStartingChannel = 'schn', kAudioStreamPropertyLatency = 'ltnc',
	kAudioStreamPropertyVirtualFormat = 'sfmt', kAudioStreamPropertyAvailableVirtualFormats = 'sfma',
	kAudioStreamPropertyPhysicalFormat = 'pft ', kAudioStreamPropertyAvailablePhysicalFormats = 'pfta',

	kAudioStreamTerminalTypeSpeaker = 'spkr', kAudioStreamTerminalTypeHeadphones = 'hdph',
	kAudioStreamTerminalTypeMicrophone = 'micr',

	kAudioServerPlugInIOOperationReadInput = 'read', kAudioServerPlugInIOOperationWriteMix = 'rite',

	kAudioLevelControlClassID = 'levl', kAudioVolumeControlClassID = 'vlme',
	kAudioControlPropertyScope = 'cscp', kAudioControlPropertyElement = 'celm',
	kAudioLevelControlPropertyScalarValue = 'lcsv', kAudioLevelControlPropertyDecibelValue = 'lcdv',
	kAudioLevelControlPropertyDecibelRange = 'lcdr', kAudioLevelControlPropertyConvertScalarToDecibels = 'lcsd',
	kAudioLevelControlPropertyConvertDecibelsToScalar = 'lcds',
	kAudioBooleanControlClassID = 'togl', kAudioMuteControlClassID = 'mute',
	kAudioBooleanControlPropertyValue = 'bcvl',
};

/* ---- the devices ---------------------------------------------------------------------------------- */

/* Object numbers are ours to choose. A device's streams follow it: output first, then input. */
enum {
	OBJECT_PLUGIN = 1,
	OBJECT_SPEAKER, OBJECT_SPEAKER_OUTPUT,
	OBJECT_SPEAKER_INPUT,           /* iPad 9: the speaker tap (loopback) stream, unless audio_tap=0 */
	OBJECT_HAWKING, OBJECT_HAWKING_INPUT,
	OBJECT_ACTUATOR, OBJECT_ACTUATOR_OUTPUT,
	OBJECT_CODEC, OBJECT_CODEC_INPUT,
	OBJECT_SPEAKER_VOLUME,
	OBJECT_CODEC_SOURCE,
	OBJECT_USB_AUDIO,
	OBJECT_USB_OUTPUT,
	OBJECT_USB_INPUT,
	OBJECT_USB_VOLUME,
	OBJECT_USB_MUTE,
	OBJECT_USB_OUTPUT_SOURCE,
	OBJECT_USB_INPUT_SOURCE,
#ifdef HAKIOS_IOS27
	OBJECT_SPEAKER_MUTE,
#ifdef HAKIOS_AUDIO_IPAD9
	OBJECT_SPEAKER_SOURCE,
	OBJECT_LAST = OBJECT_SPEAKER_SOURCE
#else
	OBJECT_LAST = OBJECT_SPEAKER_MUTE
#endif
#else
	OBJECT_LAST = OBJECT_USB_INPUT_SOURCE
#endif
};

#define VOLUME_RANGE_DB         48.0
#define SPEAKER_SOURCE          'ispk'
#define STREAM_IS_TAP           'taps'
#define DEVICE_SUPPORTS_ISOLATED_IO 'siso'

struct device {
	AudioObjectID object;
	CFStringRef uid;
	AudioObjectID output, input;
	UInt32 output_channels, input_channels;
	/* its clock, running while anybody does I/O */
	unsigned running;
	UInt64 anchor;
	UInt64 periods;
	UInt64 timestamp, seed;
	UInt64 dma_frames;
	UInt32 dma_generation;
	Boolean dma_active;
	Boolean dma_progress_logged;
	struct hakios_zero_stamp dma_stamp;
	UInt64 dma_first_host, dma_first_sample, dma_next_check;
	unsigned dma_checks;
	UInt64 written, refused;
};

/*
 * iOS 26/27 (N104 identity): VirtualAudio routes the built-in microphone through four ports
 * ('imic', 'smic', 'fmic', 'lmic') with four-channel chains, and refuses a route with more
 * microphones than the codec's 'MCCs' (MaxInputChannelCount, 2 when absent). So the codec has four
 * input channels carrying the same samples, declares 'MCCs' = 4, and its data source control takes
 * all four at once (16 bytes).
 */
#if defined(HAKIOS_AUDIO_IPAD9)
#define SPEAKER_CHANNELS        4
#define SPEAKER_LAYOUT          (kAudioChannelLayoutTag_DiscreteInOrder | SPEAKER_CHANNELS)
#define SPEAKER_RIGHT_CHANNEL   3
#define MIC_UID                 CFSTR("Digital Mic")
#define MIC_SOURCE              'imi1'
#define CODEC_CHANNELS          2
static const UInt32 mic_sources[] = { MIC_SOURCE, 'imi2' };
static const char *const mic_names[] = { "Mic 1", "Mic 2" };
#else
#define SPEAKER_CHANNELS        HAKIOS_AUDIO_CHANNELS
#define SPEAKER_LAYOUT          kAudioChannelLayoutTag_Stereo
#define SPEAKER_RIGHT_CHANNEL   2
#define MIC_UID                 CFSTR("Codec")
#define MIC_SOURCE              'imic'
#ifdef HAKIOS_IOS27
#define CODEC_CHANNELS          4
static const UInt32 mic_sources[] = { 'imic', 'smic', 'fmic', 'lmic' };
static const char *const mic_names[] = { "Bottom", "Back", "Front", "Bottom 2" };
#else
#define CODEC_CHANNELS          1
static const UInt32 mic_sources[] = { MIC_SOURCE };
static const char *const mic_names[] = { "Bottom" };
#endif
#endif
#define MIC_SOURCES             (sizeof(mic_sources) / sizeof(mic_sources[0]))
#ifdef HAKIOS_AUDIO_IPAD9
static UInt32 mic_selected[MIC_SOURCES] = { MIC_SOURCE, 'imi2' };
static UInt32 mic_selected_count = MIC_SOURCES;
#else
static UInt32 mic_selected[MIC_SOURCES] = { MIC_SOURCE };
static UInt32 mic_selected_count = 1;
#endif
#define CUSTOM_MAX_INPUT_CHANNELS 'MCCs'
#define CUSTOM_TYPE_PROPERTY_LIST 'plst'
#define USB_LOCATION_ID 'lcID'

static struct device devices[] = {
	/* (iPad 9: the input is the tap stream; initialize() takes it away again with audio_tap=0) */
	{ .object = OBJECT_SPEAKER, .uid = CFSTR("Speaker"), .output = OBJECT_SPEAKER_OUTPUT,
	  .output_channels = SPEAKER_CHANNELS, .input = OBJECT_SPEAKER_INPUT, .input_channels = 2,
	},
	{ .object = OBJECT_HAWKING, .uid = CFSTR("Hawking"), .input = OBJECT_HAWKING_INPUT, .input_channels = 1 },
	{ .object = OBJECT_CODEC, .uid = MIC_UID, .input = OBJECT_CODEC_INPUT, .input_channels = CODEC_CHANNELS },
	/* last: the iPad 9 profile leaves it out (published_devices) */
	{ .object = OBJECT_ACTUATOR, .uid = CFSTR("Actuator"), .output = OBJECT_ACTUATOR_OUTPUT, .output_channels = 1 },
};
#define DEVICES                 (sizeof(devices) / sizeof(devices[0]))
/*
 * The devices the HAL is shown. The iPad 9 (J181) has no Taptic Engine, so iPadOS's VirtualAudio has no
 * actuator settings for its product: Device_Actuator_Aspen and AlternateVAD both ask
 * ActuatorSettingsFactory_Aspen, which throws "Invalid Product Type" for ProductID 74 (MGGetProductType
 * 0xca7d6053), and the second throw ends the plug-in's deferred initialization ("VirtualAudio PlugIn is not
 * initialized yet": no routes, no StartIO; audio8-oslog.log). initialize() drops the Actuator there unless
 * boot-arg audio_actuator=1.
 */
static unsigned published_devices = DEVICES;

#define TRANSPORT_BUILT_IN      'bltn'
#define kAudioDeviceTransportTypeUSB 'usb '
/*
 * VirtualAudio needs kAudioDevicePropertyDataSources on the codec's input and keeps only ids it
 * knows ('imic', 'smic', 'fmic', 'lmic', 'tmic', 'umic', 'imi1' to 'imi4'). The one microphone here
 * is 'imic', the bottom one.
 */
#define MANUFACTURER            CFSTR("HakiOS")
#define SOFTWARE_TIMESTAMP_PERIOD 16384
#define SPEAKER_CLOCK_DOMAIN    'hspk'

static AudioServerPlugInHostRef host;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int sink = -1;
static int usb_sink = -1;
static struct device usb_device = {
	.object = OBJECT_USB_AUDIO,
	.uid = CFSTR("HakiosUSBAudio"),
	.output = OBJECT_USB_OUTPUT,
	.output_channels = HAKIOS_AUDIO_CHANNELS,
	.input = 0,
	.input_channels = 1,
};
_Static_assert(OBJECT_USB_INPUT_SOURCE - OBJECT_USB_AUDIO + 1 == USB_OBJECT_COUNT, "USB object count");
_Static_assert((unsigned)OBJECT_LAST < USB_OBJECT_FIRST, "USB object range");
static bool usb_connected;
static uint32_t usb_object_base;
static uint32_t usb_generation;
static struct usb_device_notice usb_notice;
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
static struct usb_route_notice usb_route;
#endif
static CFStringRef usb_name_cf;
static CFStringRef usb_uid_cf;
static CFStringRef usb_model_uid_cf;
#ifdef HAKIOS_IOS27
static CFNumberRef usb_location_cf;
#endif
static Float32 usb_volume = 1.0f;
static bool usb_muted;
static bool usb_last_volume_sent;
static uint32_t usb_last_volume_below;
static uint32_t usb_last_volume_muted;
static Float64 ticks_per_frame;
static Boolean inactive[OBJECT_LAST + 1];
static Float32 volume = 1.0f;
static bool muted;
static bool trace_io;

static bool
speaker_output_selected(void)
{
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	return !__atomic_load_n(&usb_connected, __ATOMIC_ACQUIRE);
#else
	return true;
#endif
}

#define FOURCC_FORMAT "'%c%c%c%c'"
#define FOURCC(x) (int)((x) >> 24 & 0xff), (int)((x) >> 16 & 0xff), \
	(int)((x) >> 8 & 0xff), (int)((x) & 0xff)

#define SAY_RING                (64 * 1024)

static char say_ring[SAY_RING];
static size_t say_head, say_tail;
static unsigned long say_dropped, say_dropped_bytes;
static os_unfair_lock say_lock = OS_UNFAIR_LOCK_INIT;
static semaphore_t say_wake;
static bool say_threaded;
static pthread_once_t say_once = PTHREAD_ONCE_INIT;

static void
write_all(const char *text, size_t n)
{
	while (n > 0) {
		ssize_t done = write(2, text, n);

		if (done < 0 && errno == EINTR) {
			continue;
		}
		if (done <= 0) {
			return;
		}
		text += done;
		n -= (size_t)done;
	}
}

static void *
say_thread(__unused void *arg)
{
	static char chunk[4096];

	pthread_setname_np("hakios.audio.console");
	for (;;) {
		semaphore_wait(say_wake);
		for (;;) {
			unsigned long dropped = 0, dropped_bytes = 0;
			size_t n, at, first;

			os_unfair_lock_lock(&say_lock);
			n = say_head - say_tail;
			n = n < sizeof(chunk) ? n : sizeof(chunk);
			at = say_tail % SAY_RING;
			first = n < SAY_RING - at ? n : SAY_RING - at;
			memcpy(chunk, say_ring + at, first);
			memcpy(chunk + first, say_ring, n - first);
			say_tail += n;
			if (n == 0) {
				dropped = say_dropped;
				dropped_bytes = say_dropped_bytes;
				say_dropped = say_dropped_bytes = 0;
			}
			os_unfair_lock_unlock(&say_lock);
			if (n == 0) {
				if (dropped != 0) {
					char line[128];
					int l = snprintf(line, sizeof(line), "hakios: audio: %lu console lines (%lu bytes) dropped: "
					    "the console was behind\n", dropped, dropped_bytes);

					write_all(line, (size_t)l);
				}
				break;
			}
			write_all(chunk, n);
		}
	}
	return NULL;
}

static void
say_start(void)
{
	pthread_attr_t attr;
	pthread_t thread;

	if (semaphore_create(mach_task_self(), &say_wake, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) {
		return;
	}
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	say_threaded = pthread_create(&thread, &attr, say_thread, NULL) == 0;
	pthread_attr_destroy(&attr);
}

static void
say_put(const char *text, size_t n)
{
	bool queued = false;

	pthread_once(&say_once, say_start);
	if (!say_threaded) {
		write_all(text, n);
		return;
	}
	os_unfair_lock_lock(&say_lock);
	if (SAY_RING - (say_head - say_tail) >= n) {
		size_t at = say_head % SAY_RING, first = n < SAY_RING - at ? n : SAY_RING - at;

		memcpy(say_ring + at, text, first);
		memcpy(say_ring, text + first, n - first);
		say_head += n;
		queued = true;
	} else {
		say_dropped++;
		say_dropped_bytes += n;
	}
	os_unfair_lock_unlock(&say_lock);
	if (queued) {
		semaphore_signal(say_wake);
	}
}

static void
say(const char *format, ...)
{
	char line[256];
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(line, sizeof(line), format, ap);
	va_end(ap);
	if (n <= 0) {
		return;
	}
	if (n > (int)sizeof(line) - 1) {
		n = sizeof(line) - 1;
	}
	say_put(line, (size_t)n);
}

/* audiomxd's (VirtualAudio's) os_log on the console as well */
#include "audio_oslog.c"

#define WATCH_SLOTS             16
#define WATCH_PERIOD_MS         250
#define WATCH_CALL_MS           1000
#define WATCH_CALL_AGAIN_MS     4000
#define WATCH_LOCK_MS           20
#define WATCH_MIX_MS            300
#define WATCH_CLOCK_MS          200
#define WATCH_LATE_MS           500

struct watch_slot {
	uint64_t since;
	uint64_t said_at;
	uint64_t thread;
	const char *what;
	AudioObjectID object;
	UInt32 selector;
};

static struct watch_slot watch_slots[WATCH_SLOTS];
static mach_timebase_info_data_t watch_timebase;
static const char *lock_holder;
static uint64_t lock_since;
static uint64_t speaker_last_mix, speaker_last_stamp, speaker_last_dma;
static unsigned zero_stamp_backwards;

static uint64_t
ticks_to_ms(uint64_t ticks)
{
	if (watch_timebase.denom == 0) {
		mach_timebase_info(&watch_timebase);
	}
	return ticks * watch_timebase.numer / watch_timebase.denom / 1000000;
}

static uint64_t
ms_to_ticks(uint64_t ms)
{
	if (watch_timebase.denom == 0) {
		mach_timebase_info(&watch_timebase);
	}
	return ms * 1000000 * watch_timebase.denom / watch_timebase.numer;
}

static uint64_t
ms_since(uint64_t then)
{
	uint64_t now = mach_absolute_time();

	return then != 0 && now > then ? ticks_to_ms(now - then) : 0;
}

static struct watch_slot *
watch_enter(const char *what, AudioObjectID object, UInt32 selector)
{
	uint64_t now = mach_absolute_time();

	for (unsigned i = 0; i < WATCH_SLOTS; i++) {
		struct watch_slot *s = &watch_slots[i];
		uint64_t expected = 0;

		if (__atomic_compare_exchange_n(&s->since, &expected, UINT64_MAX, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) {
			s->what = what;
			s->object = object;
			s->selector = selector;
			pthread_threadid_np(NULL, &s->thread);
			__atomic_store_n(&s->said_at, 0, __ATOMIC_RELAXED);
			__atomic_store_n(&s->since, now, __ATOMIC_RELEASE);
			return s;
		}
	}
	return NULL;
}

static void
watch_leave(struct watch_slot **slot)
{
	struct watch_slot *s = *slot;
	uint64_t since;

	if (s == NULL) {
		return;
	}
	since = __atomic_load_n(&s->since, __ATOMIC_ACQUIRE);
	if (__atomic_load_n(&s->said_at, __ATOMIC_ACQUIRE) != 0) {
		say("hakios: audio: %s object %u " FOURCC_FORMAT " on thread %llu returned after %llu ms\n", s->what,
		    (unsigned)s->object, FOURCC(s->selector), (unsigned long long)s->thread,
		    (unsigned long long)ms_since(since));
	}
	__atomic_store_n(&s->since, 0, __ATOMIC_RELEASE);
}

#define WATCH(what, object, selector) \
	struct watch_slot *watch_slot __attribute__((cleanup(watch_leave))) = watch_enter(what, object, selector)

static void
lock_take(const char *who)
{
	const char *holder = __atomic_load_n(&lock_holder, __ATOMIC_RELAXED);
	uint64_t held = __atomic_load_n(&lock_since, __ATOMIC_RELAXED);
	uint64_t asked = mach_absolute_time(), got;

	pthread_mutex_lock(&lock);
	got = mach_absolute_time();
	if (ticks_to_ms(got - asked) >= WATCH_LOCK_MS) {
		say("hakios: audio: %s waited %llu ms for the plug-in lock (%s had it for %llu ms when asked)\n", who,
		    (unsigned long long)ticks_to_ms(got - asked), holder != NULL ? holder : "nobody",
		    (unsigned long long)(held != 0 && asked > held ? ticks_to_ms(asked - held) : 0));
	}
	__atomic_store_n(&lock_holder, who, __ATOMIC_RELAXED);
	__atomic_store_n(&lock_since, got, __ATOMIC_RELAXED);
}

static void
lock_give(void)
{
	const char *who = lock_holder;
	uint64_t held = ms_since(lock_since);

	__atomic_store_n(&lock_holder, NULL, __ATOMIC_RELAXED);
	__atomic_store_n(&lock_since, 0, __ATOMIC_RELAXED);
	pthread_mutex_unlock(&lock);
	if (held >= WATCH_LOCK_MS) {
		say("hakios: audio: %s held the plug-in lock %llu ms\n", who, (unsigned long long)held);
	}
}

/* The volume control's scale: a straight line of decibels over VOLUME_RANGE_DB. */
static Float32
scalar_to_db(Float32 scalar)
{
	scalar = scalar < 0 ? 0 : scalar > 1 ? 1 : scalar;
	return (Float32)(-VOLUME_RANGE_DB * (1.0 - scalar));
}

static Float32
db_to_scalar(Float32 db)
{
	Float32 scalar = (Float32)(1.0 + db / VOLUME_RANGE_DB);

	return scalar < 0 ? 0 : scalar > 1 ? 1 : scalar;
}

static bool last_volume_sent;
static uint32_t last_volume_below;
static uint32_t last_volume_muted;

/* The volume, to the kernel. With the lock held. */
static void
volume_to_kernel(void)
{
	struct hakios_audio_volume v = { (uint32_t)lround(-scalar_to_db(volume) * 8), muted || volume <= 0 };

	if (sink < 0) {
		last_volume_sent = false;
		say("hakios: audio: Speaker volume %.3f queued until %s opens\n", volume, HAKIOS_AUDIO_DEVICE);
		return;
	}
	if (last_volume_sent && v.below == last_volume_below && v.muted == last_volume_muted) {
		return;
	}
	if (ioctl(sink, HAKIOS_AUDIO_SET_VOLUME, &v) < 0) {
		say("hakios: audio: the volume %.3f could not be given to the kernel (%s)\n", volume, strerror(errno));
		return;
	}
	last_volume_sent = true;
	last_volume_below = v.below;
	last_volume_muted = v.muted;
	say("hakios: audio: the volume is %.3f: %s%.1f dB under the loudest\n", volume, v.muted ? "silence, " : "",
	    v.below / 8.0);
}

static void
usb_volume_to_kernel(void)
{
	struct hakios_audio_volume v = {
		(uint32_t)lround(-scalar_to_db(usb_volume) * 8),
		usb_muted || usb_volume <= 0,
	};

	if (usb_sink < 0) {
		usb_last_volume_sent = false;
		return;
	}
	if (usb_last_volume_sent && v.below == usb_last_volume_below && v.muted == usb_last_volume_muted) {
		return;
	}
	if (ioctl(usb_sink, HAKIOS_AUDIO_SET_VOLUME, &v) < 0) {
		return;
	}
	usb_last_volume_sent = true;
	usb_last_volume_below = v.below;
	usb_last_volume_muted = v.muted;
	say("hakios: audio: USB volume is %.3f: %s%.1f dB under the loudest\n", usb_volume,
	    v.muted ? "silence, " : "", v.below / 8.0);
}

static AudioObjectID
local_object(AudioObjectID object)
{
	AudioObjectID local = usb_object_local(object, usb_connected ? usb_object_base : 0, OBJECT_USB_AUDIO);
	if ((local == OBJECT_USB_INPUT || local == OBJECT_USB_INPUT_SOURCE) && usb_device.input == 0)
		return 0;
	return local;
}

static AudioObjectID
published_usb_object(AudioObjectID object)
{
	return usb_object_base + (object - OBJECT_USB_AUDIO);
}

/* The device with this object number, or the one this stream belongs to; NULL = neither. */
static struct device *
device_of(AudioObjectID object)
{
	for (unsigned i = 0; i < published_devices; i++) {
		if (object == devices[i].object || (object != 0 && (object == devices[i].output || object == devices[i].input))) {
			return &devices[i];
		}
	}
	if (object >= OBJECT_USB_AUDIO && object <= OBJECT_USB_INPUT && usb_connected &&
	    (object == OBJECT_USB_AUDIO ||
	    (usb_device.output != 0 && object == usb_device.output) ||
	    (usb_device.input != 0 && object == usb_device.input))) {
		return &usb_device;
	}
	return NULL;
}

/* The speaker exposes a Float32 virtual format and takes packed S16 in WriteMix. */
static AudioStreamBasicDescription
format_of(AudioObjectID stream, Boolean virtual)
{
	const struct device *d = device_of(stream);
	UInt32 channels = stream == d->output ? d->output_channels : d->input_channels;
#ifdef HAKIOS_IOS27
	Boolean floating = (stream == OBJECT_SPEAKER_OUTPUT || stream == OBJECT_USB_OUTPUT) && virtual;
#else
	Boolean floating = false;
	(void)virtual;
#endif
	UInt32 bytes = floating ? sizeof(Float32) : sizeof(int16_t);

	return (AudioStreamBasicDescription) {
		       .mSampleRate = HAKIOS_AUDIO_RATE, .mFormatID = kAudioFormatLinearPCM,
		       .mFormatFlags = (floating ? kAudioFormatFlagIsFloat : kAudioFormatFlagIsSignedInteger) | kAudioFormatFlagIsPacked,
		       .mBytesPerPacket = bytes * channels, .mFramesPerPacket = 1, .mBytesPerFrame = bytes * channels,
		       .mChannelsPerFrame = channels, .mBitsPerChannel = bytes * 8,
	};
}

static HRESULT
query_interface(void *driver, REFIID uuid, LPVOID *interface)
{
	CFUUIDRef requested = CFUUIDCreateFromUUIDBytes(NULL, uuid);
	Boolean ours = CFEqual(requested, IUnknownUUID) || CFEqual(requested, kAudioServerPlugInDriverInterfaceUUID);

	CFRelease(requested);
	if (interface == NULL || !ours) {
		return E_NOINTERFACE;
	}
	*interface = driver;
	return S_OK;
}

static ULONG
add_ref(__unused void *driver)
{
	return 1;
}

static ULONG
release(__unused void *driver)
{
	return 1;
}

static void watch_start(void);
static void watch_usb(bool notify);

static OSStatus
initialize(__unused AudioServerPlugInDriverRef driver, AudioServerPlugInHostRef the_host)
{
	mach_timebase_info_data_t timebase;
	const char *trace = getenv("HAKIOS_AUDIO_TRACE_IO");

	host = the_host;
#ifdef HAKIOS_AUDIO_TRACE_IO
	trace_io = trace == NULL || strcmp(trace, "0") != 0;
#else
	trace_io = trace != NULL && strcmp(trace, "1") == 0;
#endif
	mach_timebase_info(&timebase);
	ticks_per_frame = 1e9 * timebase.denom / timebase.numer / HAKIOS_AUDIO_RATE;
	sink = open(HAKIOS_AUDIO_DEVICE, O_WRONLY | O_NONBLOCK);
	say("hakios: audio: published Speaker (bltn, 48000 Hz, %u output channels, volume control, %s: %s)\n",
	    SPEAKER_CHANNELS, HAKIOS_AUDIO_DEVICE, sink < 0 ? strerror(errno) : "open");
#ifdef HAKIOS_AUDIO_IPAD9
	/*
	 * The speaker's tap stream. VirtualAudio's Device_Speaker (configure, vtable slot 0x88) first compares
	 * the product's tap-stream policy with the device: GetTapStreamIndex (slot 0x148) is the device's last
	 * input stream when that stream answers 'taps' (global) nonzero, else none, and a mismatch throws
	 * "TapStream is enabled by policy but not found" (or "... disabled by policy but found") before the
	 * output data source is ever set -- which matches audio7-live.log: no SetPropertyData on 'ispk', no
	 * client, no StartIO. The stock J181 tree has the loopback of the speaker's I2S for it (mca2
	 * audio-loopback, data source "Loopback") and the product supports Siri barge-in, which needs that
	 * reference. So the Speaker has a two-channel input marked as the tap (silence: the speaker graph
	 * makes its own zero telemetry, and nothing here records the I2S); boot-arg audio_tap=0 takes it away,
	 * for the other answer to the policy.
	 */
	if (boot_arg_number("audio_tap", 1) == 0) {
		devices[0].input = 0;
		devices[0].input_channels = 0;
	}
	if (boot_arg_number("audio_actuator", 0) == 0) {
		published_devices = DEVICES - 1;
	}
	say("hakios: audio: iPad12,1/iPad12,2 (iPad 9) profile, Speaker (ispk%s) and Digital Mic (imi1, imi2), %s\n",
	    devices[0].input != 0 ? ", tap stream: 2 input channels, 'taps' 1" : ", no tap stream: audio_tap=0",
	    published_devices == DEVICES ? "Actuator published: audio_actuator=1" : "no Actuator (no Taptic Engine on J181)");
#endif
	watch_usb(false);
	watch_start();
	return 0;
}

static OSStatus
create_device(__unused AudioServerPlugInDriverRef driver, __unused CFDictionaryRef description,
    const AudioServerPlugInClientInfo *client, __unused AudioObjectID *object)
{
	say("hakios: audio: CreateDevice pid %d unsupported\n", client == NULL ? -1 : (int)client->mProcessID);
	return kAudioHardwareUnsupportedOperationError;
}

static OSStatus
destroy_device(__unused AudioServerPlugInDriverRef driver, __unused AudioObjectID object)
{
	return kAudioHardwareUnsupportedOperationError;
}

static OSStatus
add_device_client(__unused AudioServerPlugInDriverRef driver, AudioObjectID object,
    const AudioServerPlugInClientInfo *client)
{
	lock_take(__func__);
	AudioObjectID local = local_object(object);
	const struct device *d = device_of(local);

	if (d == NULL || local != d->object) {
		lock_give();
		return kAudioHardwareBadObjectError;
	}
	if (client != NULL) {
		const char *uid = CFStringGetCStringPtr(d == &usb_device && usb_uid_cf != NULL ? usb_uid_cf : d->uid,
		    kCFStringEncodingUTF8);

		say("hakios: audio: %s AddDeviceClient %u (pid %d, local object %u)\n",
		    uid == NULL ? "-" : uid, (unsigned)client->mClientID, (int)client->mProcessID, (unsigned)object);
	}
	lock_give();
	return 0;
}

static OSStatus
device_client(__unused AudioServerPlugInDriverRef driver, __unused AudioObjectID object,
    __unused const AudioServerPlugInClientInfo *client)
{
	return 0;
}

static OSStatus
configuration_change(__unused AudioServerPlugInDriverRef driver, __unused AudioObjectID object, __unused UInt64 action,
    __unused void *info)
{
	return 0;
}

/* A property's value: `size` bytes of it, or a list with nothing in it, or (neither) no such property. */
struct value {
	UInt32 size;
	UInt32 usb_generation;
	AudioObjectID usb_device_id;
	bool empty;
	bool cf_object;
	union {
		UInt32 words[8];
		Float64 number;
		Float32 decimal;
		CFTypeRef cf;
		AudioValueRange range;
		AudioStreamBasicDescription format;
		AudioStreamRangedDescription ranged;
		AudioChannelLayout layout;
	} u;
};

static struct value
property(AudioObjectID object, const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier)
{
	UInt32 selector = address->mSelector, scope = address->mScope;
	const struct device *d = device_of(object);
	struct value v;
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_IPAD9)
	bool speaker_source = object == OBJECT_SPEAKER_SOURCE;
#else
	bool speaker_source = false;
#endif

	memset(&v, 0, sizeof(v));
#define WORD(x)         (v.u.words[0] = (x), v.size = sizeof(UInt32))
#define LIST(x)         (v.u.words[v.size / sizeof(UInt32)] = (x), v.size += sizeof(UInt32))
#define CF_VALUE(x)     (v.u.cf = (x), v.cf_object = true, v.size = sizeof(CFTypeRef))
#define FLOAT(x)        (v.u.decimal = (x), v.size = sizeof(Float32))
#ifdef HAKIOS_IOS27
	if (selector == kAudioObjectPropertyCustomPropertyInfoList && scope == kAudioObjectPropertyScopeGlobal &&
	    address->mElement == 0 && object >= OBJECT_PLUGIN && object <= OBJECT_LAST) {
		if (object == OBJECT_CODEC || (object == OBJECT_USB_AUDIO && usb_connected)) {
			LIST(object == OBJECT_CODEC ? CUSTOM_MAX_INPUT_CHANNELS : USB_LOCATION_ID);
			LIST(CUSTOM_TYPE_PROPERTY_LIST);
			LIST(0);
		} else {
			v.empty = true;
		}
		return v;
	}
#endif
	if (object == OBJECT_SPEAKER_VOLUME || object == OBJECT_USB_VOLUME) {
		bool is_usb = object == OBJECT_USB_VOLUME;
		Float32 cur_vol = is_usb ? usb_volume : volume;

		if (is_usb && !usb_connected && usb_device.running == 0) {
			return v;
		}
		switch (selector) {
		case kAudioObjectPropertyBaseClass:
			WORD(kAudioLevelControlClassID);
			break;
		case kAudioObjectPropertyClass:
			WORD(kAudioVolumeControlClassID);
			break;
		case kAudioObjectPropertyOwner:
			WORD(is_usb ? published_usb_object(OBJECT_USB_AUDIO) : OBJECT_SPEAKER);
			break;
		case kAudioObjectPropertyOwnedObjects:
			v.empty = true;
			break;
		case kAudioControlPropertyScope:
			WORD(kAudioObjectPropertyScopeOutput);
			break;
		case kAudioControlPropertyElement:
			WORD(0);
			break;
		case kAudioLevelControlPropertyScalarValue:
			FLOAT(cur_vol);
			break;
		case kAudioLevelControlPropertyDecibelValue:
			FLOAT(scalar_to_db(cur_vol));
			break;
		case kAudioLevelControlPropertyDecibelRange:
			v.u.range.mMinimum = -VOLUME_RANGE_DB;
			v.u.range.mMaximum = 0;
			v.size = sizeof(AudioValueRange);
			break;
		case kAudioLevelControlPropertyConvertScalarToDecibels:
		case kAudioLevelControlPropertyConvertDecibelsToScalar:
			FLOAT(0);
			break;
		}
		return v;
	}
	if (object == OBJECT_USB_MUTE) {
		if (!usb_connected && usb_device.running == 0) {
			return v;
		}
		switch (selector) {
		case kAudioObjectPropertyBaseClass:
			WORD(kAudioBooleanControlClassID);
			break;
		case kAudioObjectPropertyClass:
			WORD(kAudioMuteControlClassID);
			break;
		case kAudioObjectPropertyOwner:
			WORD(published_usb_object(OBJECT_USB_AUDIO));
			break;
		case kAudioObjectPropertyOwnedObjects:
			v.empty = true;
			break;
		case kAudioControlPropertyScope:
			WORD(kAudioObjectPropertyScopeOutput);
			break;
		case kAudioControlPropertyElement:
			WORD(0);
			break;
		case kAudioBooleanControlPropertyValue:
			WORD(usb_muted);
			break;
		}
		return v;
	}
#ifdef HAKIOS_IOS27
	if (object == OBJECT_SPEAKER_MUTE) {
		switch (selector) {
		case kAudioObjectPropertyBaseClass:
			WORD(kAudioBooleanControlClassID);
			break;
		case kAudioObjectPropertyClass:
			WORD(kAudioMuteControlClassID);
			break;
		case kAudioObjectPropertyOwner:
			WORD(OBJECT_SPEAKER);
			break;
		case kAudioObjectPropertyOwnedObjects:
			v.empty = true;
			break;
		case kAudioControlPropertyScope:
			WORD(kAudioObjectPropertyScopeOutput);
			break;
		case kAudioControlPropertyElement:
			WORD(0);
			break;
		case kAudioBooleanControlPropertyValue:
			WORD(muted);
			break;
		}
		return v;
	}
#endif
	bool usb_source = object == OBJECT_USB_INPUT_SOURCE || object == OBJECT_USB_OUTPUT_SOURCE;
	if (usb_source && (!usb_connected ||
	    (object == OBJECT_USB_INPUT_SOURCE ? usb_device.input == 0 : usb_device.output == 0)))
		return v;
	if (object == OBJECT_CODEC_SOURCE || speaker_source || usb_source) {
		switch (selector) {
		case kAudioObjectPropertyBaseClass:
			WORD(kAudioSelectorControlClassID);
			break;
		case kAudioObjectPropertyClass:
			WORD(kAudioDataSourceControlClassID);
			break;
		case kAudioObjectPropertyOwner:
			WORD(usb_source ? published_usb_object(OBJECT_USB_AUDIO) :
			    speaker_source ? OBJECT_SPEAKER : OBJECT_CODEC);
			break;
		case kAudioObjectPropertyOwnedObjects:
			v.empty = true;
			break;
		case kAudioControlPropertyScope:
			WORD(speaker_source || object == OBJECT_USB_OUTPUT_SOURCE ?
			    kAudioObjectPropertyScopeOutput : kAudioObjectPropertyScopeInput);
			break;
		case kAudioControlPropertyElement:
			WORD(0);
			break;
		case kAudioSelectorControlPropertyCurrentItem:
			if (usb_source) {
				WORD(kAudioDeviceTransportTypeUSB);
				break;
			}
			if (speaker_source) {
				WORD(SPEAKER_SOURCE);
				break;
			}
			for (UInt32 i = 0; i < mic_selected_count; i++) {
				LIST(mic_selected[i]);
			}
			break;
		case kAudioSelectorControlPropertyAvailableItems:
			if (usb_source) {
				WORD(kAudioDeviceTransportTypeUSB);
				break;
			}
			if (speaker_source) {
				WORD(SPEAKER_SOURCE);
				break;
			}
			for (UInt32 i = 0; i < MIC_SOURCES; i++) {
				LIST(mic_sources[i]);
			}
			break;
		case kAudioSelectorControlPropertyItemKind:
			if (usb_source && (qualifier_size == 0 || (qualifier_size == sizeof(UInt32) &&
			    qualifier != NULL && *(const UInt32 *)qualifier == kAudioDeviceTransportTypeUSB)))
				WORD(kAudioDeviceTransportTypeUSB);
			break;
		case kAudioSelectorControlPropertyItemName:
			if (usb_source) {
				if (qualifier_size == 0 || (qualifier_size == sizeof(UInt32) && qualifier != NULL &&
				    *(const UInt32 *)qualifier == kAudioDeviceTransportTypeUSB))
					CF_VALUE(usb_name_cf != NULL ? usb_name_cf : CFSTR("USB Audio"));
				break;
			}
			CF_VALUE(CFSTR(""));
			if (speaker_source) {
				if (qualifier_size == sizeof(UInt32) && qualifier != NULL && *(const UInt32 *)qualifier == SPEAKER_SOURCE) {
					CF_VALUE(CFSTR("Built-In Speaker"));
				}
				break;
			}
			for (UInt32 i = 0; i < MIC_SOURCES && qualifier_size == sizeof(UInt32) && qualifier != NULL; i++) {
				if (*(const UInt32 *)qualifier == mic_sources[i]) {
					static CFStringRef names[MIC_SOURCES];

					if (names[i] == NULL) {
						names[i] = CFStringCreateWithCString(NULL, mic_names[i], kCFStringEncodingUTF8);
					}
					CF_VALUE(names[i]);
				}
			}
			break;
		}
		return v;
	}
	if (object != OBJECT_PLUGIN && d == NULL) {
		return v;
	}
	switch (selector) {
	case kAudioObjectPropertyBaseClass:
		WORD(kAudioObjectClassID);
		return v;
	case kAudioObjectPropertyClass:
		WORD(object == OBJECT_PLUGIN ? kAudioPlugInClassID : object == d->object ? kAudioDeviceClassID : kAudioStreamClassID);
		return v;
	case kAudioObjectPropertyOwner:
		WORD(object == OBJECT_PLUGIN ? 0 : object == d->object ? OBJECT_PLUGIN :
	    d == &usb_device ? published_usb_object(OBJECT_USB_AUDIO) : d->object);
		return v;
	}
	if (object == OBJECT_PLUGIN) {
		switch (selector) {
		case kAudioObjectPropertyManufacturer:
			CF_VALUE(MANUFACTURER);
			break;
		case kAudioObjectPropertyOwnedObjects:
		case kAudioPlugInPropertyDeviceList:
			for (unsigned i = 0; i < published_devices; i++) {
				LIST(devices[i].object);
			}
			if (usb_connected) {
				LIST(published_usb_object(OBJECT_USB_AUDIO));
			}
			break;
		case kAudioPlugInPropertyBoxList:
		case kAudioPlugInPropertyClockDeviceList:
			v.empty = true;
			break;
		case kAudioPlugInPropertyTranslateUIDToBox:
			WORD(0);
			break;
		case kAudioPlugInPropertyTranslateUIDToDevice:
			WORD(0);
			for (unsigned i = 0; i < published_devices; i++) {
				if (qualifier_size == sizeof(CFStringRef) && qualifier != NULL && *(const CFStringRef *)qualifier != NULL &&
				    CFEqual(*(const CFStringRef *)qualifier, devices[i].uid)) {
					WORD(devices[i].object);
				}
			}
			if (usb_connected && qualifier_size == sizeof(CFStringRef) && qualifier != NULL &&
			    *(const CFStringRef *)qualifier != NULL &&
			    CFEqual(*(const CFStringRef *)qualifier, usb_uid_cf != NULL ? usb_uid_cf : usb_device.uid)) {
				WORD(published_usb_object(OBJECT_USB_AUDIO));
			}
			break;
		case kAudioPlugInPropertyResourceBundle:
			CF_VALUE(CFSTR(""));
			break;
		}
	} else if (object == d->object) {
		switch (selector) {
		case kAudioObjectPropertyManufacturer:
			CF_VALUE(MANUFACTURER);
			break;
		case kAudioObjectPropertyName:
			if (object == OBJECT_USB_AUDIO) {
				CF_VALUE(usb_name_cf != NULL ? usb_name_cf : CFSTR("USB Audio"));
			} else {
				CF_VALUE(d->uid);
			}
			break;
		case kAudioDevicePropertyDeviceUID:
			if (object == OBJECT_USB_AUDIO) {
				CF_VALUE(usb_uid_cf != NULL ? usb_uid_cf : d->uid);
			} else {
				CF_VALUE(d->uid);
			}
			break;
		case kAudioDevicePropertyModelUID:
			CF_VALUE(d == &usb_device && usb_model_uid_cf != NULL ? usb_model_uid_cf : d->uid);
			break;
		case kAudioDevicePropertyTransportType:
			WORD(object == OBJECT_USB_AUDIO ? kAudioDeviceTransportTypeUSB : TRANSPORT_BUILT_IN);
			break;
#ifdef HAKIOS_IOS27
		case USB_LOCATION_ID:
			if (object == OBJECT_USB_AUDIO && usb_connected &&
			    scope == kAudioObjectPropertyScopeGlobal && address->mElement == 0) {
				if (usb_location_cf == NULL) {
					int64_t location = usb_location_id(usb_object_base, usb_connected);

					usb_location_cf = CFNumberCreate(NULL, kCFNumberSInt64Type, &location);
				}
				if (usb_location_cf != NULL)
					CF_VALUE(usb_location_cf);
			}
			break;
		case kAudioDevicePropertyAllowsAutoRoute:
			if (scope == kAudioObjectPropertyScopeGlobal && address->mElement == 0) {
				WORD((object == OBJECT_SPEAKER && speaker_output_selected()) ||
				    object == OBJECT_CODEC || object == OBJECT_USB_AUDIO);
			}
			break;
		case DEVICE_ROUTE_OVERRIDE:
			if (scope == kAudioObjectPropertyScopeGlobal && address->mElement == 0) {
				WORD(0);
			}
			break;
#endif
		case kAudioDevicePropertyRelatedDevices:
			WORD(d == &usb_device ? published_usb_object(OBJECT_USB_AUDIO) : d->object);
			break;
		case kAudioDevicePropertyClockDomain:
			WORD(object == OBJECT_SPEAKER ? SPEAKER_CLOCK_DOMAIN : 0);
			break;
		case DEVICE_SUPPORTS_ISOLATED_IO:
			if (object == OBJECT_USB_AUDIO && scope == kAudioObjectPropertyScopeGlobal && address->mElement == 0)
				WORD(0);
			break;
		case kAudioDevicePropertyLatency:
		case kAudioDevicePropertySafetyOffset:
			WORD(0);
			break;
		case kAudioDevicePropertyIsHidden:
#ifdef HAKIOS_AUDIO_IPAD9
			WORD(object == OBJECT_ACTUATOR);
#else
			WORD(0);
#endif
			break;
		case kAudioDevicePropertyDeviceIsAlive:
			if (object == OBJECT_USB_AUDIO) {
				WORD(usb_connected && usb_sink >= 0);
			} else {
#ifdef HAKIOS_IOS27
				WORD(object != OBJECT_SPEAKER || (sink >= 0 && speaker_output_selected()));
#else
				WORD(1);
#endif
			}
			break;
		case kAudioDevicePropertyDeviceCanBeDefaultDevice:
			if (object == OBJECT_USB_AUDIO) {
				WORD(scope == kAudioObjectPropertyScopeInput ? d->input != 0 : d->output != 0);
			} else {
				WORD(scope == kAudioObjectPropertyScopeInput ? object == OBJECT_CODEC :
				    object == OBJECT_SPEAKER && speaker_output_selected());
			}
			break;
		case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
			WORD(scope != kAudioObjectPropertyScopeInput &&
			    ((object == OBJECT_SPEAKER && speaker_output_selected()) ||
			    (object == OBJECT_USB_AUDIO && d->output != 0)));
			break;
		case kAudioDevicePropertyDeviceIsRunning:
			WORD(d->running != 0);
			break;
		case kAudioObjectPropertyOwnedObjects:
		case kAudioDevicePropertyStreams:
		case kAudioObjectPropertyControlList:
			if (selector != kAudioObjectPropertyControlList) {
				if (scope != kAudioObjectPropertyScopeInput && d->output != 0) {
					LIST(d == &usb_device ? published_usb_object(d->output) : d->output);
				}
				if (scope != kAudioObjectPropertyScopeOutput && d->input != 0) {
					LIST(d == &usb_device ? published_usb_object(d->input) : d->input);
				}
			}
			if (selector != kAudioDevicePropertyStreams) {
				if (object == OBJECT_SPEAKER && scope != kAudioObjectPropertyScopeInput) {
					LIST(OBJECT_SPEAKER_VOLUME);
#ifdef HAKIOS_IOS27
					LIST(OBJECT_SPEAKER_MUTE);
#ifdef HAKIOS_AUDIO_IPAD9
					LIST(OBJECT_SPEAKER_SOURCE);
#endif
#endif
				}
				if (d == &usb_device) {
					if (d->output != 0 && scope != kAudioObjectPropertyScopeInput) {
						LIST(published_usb_object(OBJECT_USB_VOLUME));
						LIST(published_usb_object(OBJECT_USB_MUTE));
						LIST(published_usb_object(OBJECT_USB_OUTPUT_SOURCE));
					}
					if (d->input != 0 && scope != kAudioObjectPropertyScopeOutput)
						LIST(published_usb_object(OBJECT_USB_INPUT_SOURCE));
				}
				if (object == OBJECT_CODEC && scope != kAudioObjectPropertyScopeOutput) {
					LIST(OBJECT_CODEC_SOURCE);
				}
			}
			v.empty = v.size == 0;
			break;
		case kAudioDevicePropertyDataSource:
		case kAudioDevicePropertyDataSources:
			if (d == &usb_device && ((scope == kAudioObjectPropertyScopeOutput && d->output != 0) ||
			    (scope == kAudioObjectPropertyScopeInput && d->input != 0)))
				WORD(kAudioDeviceTransportTypeUSB);
			break;
		case kAudioDevicePropertyNominalSampleRate:
			v.u.number = HAKIOS_AUDIO_RATE;
			v.size = sizeof(Float64);
			break;
		case kAudioDevicePropertyAvailableNominalSampleRates:
			v.u.range.mMinimum = v.u.range.mMaximum = HAKIOS_AUDIO_RATE;
			v.size = sizeof(AudioValueRange);
			break;
#ifdef HAKIOS_IOS27
		case CUSTOM_MAX_INPUT_CHANNELS:
			if (d->object == OBJECT_CODEC) {
				static CFDictionaryRef channels;

				if (channels == NULL) {
					int n = CODEC_CHANNELS;
					CFNumberRef count = CFNumberCreate(NULL, kCFNumberIntType, &n);
					const void *key = CFSTR("MaxInputChannelCount"), *value = count;

					channels = CFDictionaryCreate(NULL, &key, &value, 1, &kCFTypeDictionaryKeyCallBacks,
					    &kCFTypeDictionaryValueCallBacks);
					CFRelease(count);
				}
				CF_VALUE(channels);
			}
			break;
#endif
		case kAudioDevicePropertyPreferredChannelsForStereo:
			if ((scope == kAudioObjectPropertyScopeInput ? d->input_channels : d->output_channels) >= 2) {
				v.u.words[0] = 1;
				v.u.words[1] = (scope == kAudioObjectPropertyScopeInput || object == OBJECT_USB_AUDIO) ? 2 : SPEAKER_RIGHT_CHANNEL;
				v.size = 2 * sizeof(UInt32);
			}
			break;
		case kAudioDevicePropertyPreferredChannelLayout:
			if (object == OBJECT_SPEAKER && scope == kAudioObjectPropertyScopeOutput) {
				v.u.layout.mChannelLayoutTag = SPEAKER_LAYOUT;
				v.size = offsetof(AudioChannelLayout, mChannelDescriptions);
			} else if (object == OBJECT_USB_AUDIO && scope == kAudioObjectPropertyScopeOutput) {
				v.u.layout.mChannelLayoutTag = kAudioChannelLayoutTag_Stereo;
				v.size = offsetof(AudioChannelLayout, mChannelDescriptions);
			}
			break;
		case kAudioDevicePropertyZeroTimeStampPeriod:
			WORD(object == OBJECT_SPEAKER || object == OBJECT_CODEC || object == OBJECT_USB_AUDIO ?
			    HAKIOS_AUDIO_CLOCK_FRAMES : SOFTWARE_TIMESTAMP_PERIOD);
			break;
		case kAudioDevicePropertyClockAlgorithm:
			WORD(kAudioDeviceClockAlgorithmSimpleIIR);
			break;
		case kAudioDevicePropertyClockIsStable:
			WORD(1);
			break;
		}
	} else {
		switch (selector) {
		case kAudioStreamPropertyIsActive:
			WORD(!inactive[object]);
			break;
		case kAudioStreamPropertyDirection:
			WORD(object == d->input);
			break;
		case kAudioStreamPropertyTerminalType:
#ifdef HAKIOS_AUDIO_IPAD9
			if (object == OBJECT_SPEAKER_INPUT) {
				WORD(kAudioStreamTerminalTypeSpeaker);
				break;
			}
#endif
			if (object == OBJECT_USB_OUTPUT) {
				WORD(kAudioStreamTerminalTypeHeadphones);
				break;
			}
			WORD(object == d->input ? kAudioStreamTerminalTypeMicrophone : kAudioStreamTerminalTypeSpeaker);
			break;
		case STREAM_IS_TAP:
			if (object == OBJECT_USB_INPUT && scope == kAudioObjectPropertyScopeGlobal && address->mElement == 0)
				WORD(0);
#ifdef HAKIOS_AUDIO_IPAD9
			if (object == OBJECT_SPEAKER_INPUT && scope == kAudioObjectPropertyScopeGlobal)
				WORD(1);
#endif
			break;
		case kAudioStreamPropertyStartingChannel:
			WORD(1);
			break;
		case kAudioStreamPropertyLatency:
			WORD(0);
			break;
		case kAudioStreamPropertyVirtualFormat:
		case kAudioStreamPropertyPhysicalFormat:
			v.u.format = format_of(object, selector == kAudioStreamPropertyVirtualFormat);
			v.size = sizeof(AudioStreamBasicDescription);
			break;
		case kAudioStreamPropertyAvailableVirtualFormats:
		case kAudioStreamPropertyAvailablePhysicalFormats:
			v.u.ranged.mFormat = format_of(object, selector == kAudioStreamPropertyAvailableVirtualFormats);
			v.u.ranged.mSampleRateRange.mMinimum = v.u.ranged.mSampleRateRange.mMaximum = HAKIOS_AUDIO_RATE;
			v.size = sizeof(AudioStreamRangedDescription);
			break;
		}
	}
#undef WORD
#undef LIST
#undef CF_VALUE
#undef FLOAT
	return v;
}

static bool
property_exists(const struct value *v)
{
	return v->size != 0 || v->empty;
}

#define QUERY_SEEN_SLOTS 1024

static bool
query_first_seen(const char *operation, AudioObjectID object, const AudioObjectPropertyAddress *address, uint64_t value)
{
	static uint64_t seen[QUERY_SEEN_SLOTS];
	const uint64_t fields[] = { object, address->mSelector, address->mScope, address->mElement, value };
	uint64_t key = 14695981039346656037ULL;
	for (const char *c = operation; *c; c++) {
		key = (key ^ (uint8_t)*c) * 1099511628211ULL;
	}
	for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		key = (key ^ fields[i]) * 1099511628211ULL;
	}
	key = key ? key : 1;
	unsigned slot = (unsigned)((key * 0x9e3779b97f4a7c15ULL) >> 54) % QUERY_SEEN_SLOTS;
	for (unsigned probe = 0; probe < QUERY_SEEN_SLOTS; probe++, slot = (slot + 1) % QUERY_SEEN_SLOTS) {
		if (seen[slot] == key) {
			return false;
		}
		if (seen[slot] == 0) {
			seen[slot] = key;
			return true;
		}
	}
	return false;
}

static struct value
query_property(const char *operation, AudioObjectID object, pid_t client,
    const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier, bool retain_cf, AudioObjectID *local_out)
{
	struct value v = { 0 };

	if (address == NULL) {
		say("hakios: audio: %s object %u pid %d missing address\n", operation, (unsigned)object, (int)client);
		return v;
	}
	lock_take(__func__);
	AudioObjectID local = local_object(object);
	const struct device *d = device_of(local);
	const char *name = d == NULL ? NULL : CFStringGetCStringPtr(d->uid, kCFStringEncodingUTF8);
	v = property(local, address, qualifier_size, qualifier);
	v.usb_generation = usb_notice.generation;
	v.usb_device_id = usb_notice.object;
	if (local_out != NULL)
		*local_out = local;
	if (retain_cf && v.cf_object && v.u.cf != NULL) {
		CFRetain(v.u.cf);
	}
	bool first = query_first_seen(operation, local, address, property_exists(&v));
	lock_give();
	if (!first) {
		return v;
	}
	say("hakios: audio: %s object %u (%s) pid %d " FOURCC_FORMAT " (%#x) " FOURCC_FORMAT
	    " element %u %s (%u bytes)\n", operation, (unsigned)object, name == NULL ? "-" : name, (int)client,
	    FOURCC(address->mSelector), (unsigned)address->mSelector, FOURCC(address->mScope),
	    (unsigned)address->mElement, property_exists(&v) ? "present" : "unsupported", (unsigned)v.size);
	return v;
}

static Boolean
has_property(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t client,
    const AudioObjectPropertyAddress *address)
{
	WATCH("HasProperty", object, address != NULL ? address->mSelector : 0);
	struct value v = query_property("HasProperty", object, client, address, 0, NULL, false, NULL);

	return property_exists(&v);
}

static bool
property_settable(AudioObjectID object, UInt32 selector)
{
	if (object == OBJECT_SPEAKER_VOLUME || object == OBJECT_USB_VOLUME) {
		return selector == kAudioLevelControlPropertyScalarValue || selector == kAudioLevelControlPropertyDecibelValue;
	}
	if (object == OBJECT_USB_MUTE) {
		return selector == kAudioBooleanControlPropertyValue;
	}
#ifdef HAKIOS_IOS27
	if (object == OBJECT_SPEAKER_MUTE) {
		return selector == kAudioBooleanControlPropertyValue;
	}
#endif
	if (object == OBJECT_CODEC_SOURCE || object == OBJECT_USB_OUTPUT_SOURCE || object == OBJECT_USB_INPUT_SOURCE) {
		return selector == kAudioSelectorControlPropertyCurrentItem;
	}
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_IPAD9)
	if (object == OBJECT_SPEAKER_SOURCE) {
		return selector == kAudioSelectorControlPropertyCurrentItem;
	}
#endif
	if (object == OBJECT_USB_AUDIO)
		return selector == kAudioDevicePropertyNominalSampleRate || selector == kAudioDevicePropertyDataSource;
	if (object == OBJECT_USB_OUTPUT || object == OBJECT_USB_INPUT)
		return selector == kAudioStreamPropertyIsActive || selector == kAudioStreamPropertyVirtualFormat ||
		       selector == kAudioStreamPropertyPhysicalFormat;
	const struct device *d = device_of(object);
	if (d == NULL) {
		return false;
	}
	if (object == d->object) {
		return selector == kAudioDevicePropertyNominalSampleRate;
	}
	return selector == kAudioStreamPropertyIsActive || selector == kAudioStreamPropertyVirtualFormat ||
	       selector == kAudioStreamPropertyPhysicalFormat;
}

static OSStatus
is_property_settable(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t client,
    const AudioObjectPropertyAddress *address, Boolean *settable)
{
	WATCH("IsPropertySettable", object, address != NULL ? address->mSelector : 0);
	AudioObjectID local = 0;
	struct value v = query_property("IsPropertySettable", object, client, address, 0, NULL, false, &local);

	if (settable == NULL || !property_exists(&v)) {
		return kAudioHardwareUnknownPropertyError;
	}
	*settable = property_settable(local, address->mSelector);
	return 0;
}

static OSStatus
get_property_data_size(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t client,
    const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier, UInt32 *size)
{
	WATCH("GetPropertyDataSize", object, address != NULL ? address->mSelector : 0);
	AudioObjectID local = 0;
	struct value v = query_property("GetPropertyDataSize", object, client, address, qualifier_size, qualifier, false, &local);

	if (size == NULL || !property_exists(&v)) {
		return local < OBJECT_PLUGIN || local > OBJECT_LAST ? kAudioHardwareBadObjectError : kAudioHardwareUnknownPropertyError;
	}
	*size = v.size;
	return 0;
}

static OSStatus
get_property_data(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t client,
    const AudioObjectPropertyAddress *address, UInt32 qualifier_size, const void *qualifier, UInt32 room, UInt32 *size,
    void *data)
{
	WATCH("GetPropertyData", object, address != NULL ? address->mSelector : 0);
	AudioObjectID local = 0;
	struct value v = query_property("GetPropertyData", object, client, address, qualifier_size, qualifier, true, &local);

	if (size == NULL || !property_exists(&v)) {
		if (v.cf_object && v.u.cf != NULL) {
			CFRelease(v.u.cf);
		}
		return local < OBJECT_PLUGIN || local > OBJECT_LAST ? kAudioHardwareBadObjectError : kAudioHardwareUnknownPropertyError;
	}
	if ((local == OBJECT_SPEAKER_VOLUME || local == OBJECT_USB_VOLUME) &&
	    (address->mSelector == kAudioLevelControlPropertyConvertScalarToDecibels ||
	    address->mSelector == kAudioLevelControlPropertyConvertDecibelsToScalar)) {
		if (room < sizeof(Float32) || data == NULL) {
			return kAudioHardwareBadPropertySizeError;
		}
		*(Float32 *)data = address->mSelector == kAudioLevelControlPropertyConvertScalarToDecibels ?
		    scalar_to_db(*(Float32 *)data) : db_to_scalar(*(Float32 *)data);
		*size = sizeof(Float32);
		return 0;
	}
#ifdef HAKIOS_AUDIO_IPAD9
	if (object == OBJECT_CODEC_SOURCE && address->mSelector == kAudioSelectorControlPropertyCurrentItem &&
	    v.size > sizeof(UInt32) && room == sizeof(UInt32)) {
		say("hakios: audio: Digital Mic current selector: HAL requested one of %u items\n",
		    (unsigned)(v.size / sizeof(UInt32)));
		v.size = sizeof(UInt32);
	}
#endif
	bool complete = v.size <= room;
	if (!complete) {
		if (address->mSelector != kAudioObjectPropertyOwnedObjects && address->mSelector != kAudioDevicePropertyStreams &&
		    address->mSelector != kAudioPlugInPropertyDeviceList && address->mSelector != kAudioObjectPropertyControlList) {
			if (v.cf_object && v.u.cf != NULL) {
				CFRelease(v.u.cf);
			}
			return kAudioHardwareBadPropertySizeError;
		}
		v.size = room - room % sizeof(UInt32);
	}
	if (v.size != 0) {
		if (data == NULL) {
			if (v.cf_object && v.u.cf != NULL) {
				CFRelease(v.u.cf);
			}
			return kAudioHardwareBadPropertySizeError;
		}
		memcpy(data, &v.u, v.size);
	}
	*size = v.size;
	bool device_list = local == OBJECT_PLUGIN && address->mSelector == kAudioPlugInPropertyDeviceList;
	bool usb_uid = local == OBJECT_USB_AUDIO && address->mSelector == kAudioDevicePropertyDeviceUID;
	if (complete && (device_list || usb_uid) && v.usb_generation != 0) {
		lock_take(__func__);
		bool first = usb_notice_observe(&usb_notice, v.usb_generation, v.usb_device_id, usb_uid);
		lock_give();
		if (first)
			say("hakios: audio: USB HAL %s gen=%u object=%u\n", usb_uid ? "uid" : "dev#",
			    (unsigned)v.usb_generation, (unsigned)v.usb_device_id);
	}
#ifdef HAKIOS_IOS27
	if (local == OBJECT_USB_AUDIO && address->mSelector == USB_LOCATION_ID) {
		lock_take(__func__);
		bool first = query_first_seen("USB location", object, address, true);
		lock_give();
		if (first)
			say("hakios: audio: USB HAL lcID gen=%u object=%u location=0x%x\n",
			    (unsigned)v.usb_generation, (unsigned)object, (unsigned)v.usb_device_id);
	}
#endif
	switch (address->mSelector) {
	case kAudioDevicePropertyDeviceCanBeDefaultDevice:
	case kAudioDevicePropertyDeviceCanBeDefaultSystemDevice:
	case kAudioDevicePropertyAllowsAutoRoute:
	case DEVICE_ROUTE_OVERRIDE:
	case kAudioDevicePropertyDeviceIsAlive:
	case kAudioDevicePropertyIsHidden:
	case kAudioDevicePropertyClockDomain:
	case kAudioDevicePropertyTransportType:
	case kAudioDevicePropertyDataSource:
	case kAudioDevicePropertyDataSources:
	case kAudioStreamPropertyTerminalType:
	case STREAM_IS_TAP:
	case kAudioSelectorControlPropertyCurrentItem:
		lock_take(__func__);
		bool first = v.size == sizeof(UInt32) && query_first_seen("local", local, address, v.u.words[0]);
		lock_give();
		if (first) {
			say("hakios: audio: local object %u " FOURCC_FORMAT " " FOURCC_FORMAT " returned %u (0x%08x)\n",
			    (unsigned)object, FOURCC(address->mSelector), FOURCC(address->mScope),
			    (unsigned)v.u.words[0], (unsigned)v.u.words[0]);
		}
		break;
	}
	return 0;
}

static OSStatus
set_property_data(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, pid_t client,
    const AudioObjectPropertyAddress *address, __unused UInt32 qualifier_size, __unused const void *qualifier, UInt32 size,
    const void *data)
{
	WATCH("SetPropertyData", object, address != NULL ? address->mSelector : 0);
	AudioObjectID published = object;
	struct value v = query_property("SetPropertyData", object, client, address, 0, NULL, false, &object);

	if (data == NULL || !property_exists(&v)) {
		return kAudioHardwareUnknownPropertyError;
	}
	if (!property_settable(object, address->mSelector)) {
		return kAudioHardwareIllegalOperationError;
	}
	if (object == OBJECT_SPEAKER_VOLUME || object == OBJECT_USB_VOLUME) {
		AudioObjectPropertyAddress changed[2] = {
			{ kAudioLevelControlPropertyScalarValue, kAudioObjectPropertyScopeGlobal, 0 },
			{ kAudioLevelControlPropertyDecibelValue, kAudioObjectPropertyScopeGlobal, 0 },
		};
		bool is_usb = object == OBJECT_USB_VOLUME;
		Float32 wanted;

		if (size != sizeof(Float32)) {
			return kAudioHardwareBadPropertySizeError;
		}
		wanted = *(const Float32 *)data;
		if (!isfinite(wanted)) {
			return kAudioHardwareIllegalOperationError;
		}
		wanted = address->mSelector == kAudioLevelControlPropertyDecibelValue ? db_to_scalar(wanted) :
		    wanted < 0 ? 0 : wanted > 1 ? 1 : wanted;
		lock_take(__func__);
		if (is_usb) {
			if (local_object(published) != object) {
				lock_give();
				return kAudioHardwareBadObjectError;
			}
			usb_volume = wanted;
			say("hakios: audio: USB volume request pid %d scalar %.3f\n", (int)client, usb_volume);
			usb_volume_to_kernel();
		} else {
			volume = wanted;
			say("hakios: audio: Speaker volume request pid %d scalar %.3f\n", (int)client, volume);
			volume_to_kernel();
		}
		lock_give();
		if (host != NULL) {
			host->PropertiesChanged(host, published, 2, changed);
		}
		return 0;
	}
	if (object == OBJECT_USB_MUTE) {
		const AudioObjectPropertyAddress changed = { kAudioBooleanControlPropertyValue, kAudioObjectPropertyScopeGlobal, 0 };

		if (size != sizeof(UInt32)) {
			return kAudioHardwareBadPropertySizeError;
		}
		lock_take(__func__);
		if (local_object(published) != object) {
			lock_give();
			return kAudioHardwareBadObjectError;
		}
		usb_muted = *(const UInt32 *)data != 0;
		usb_volume_to_kernel();
		lock_give();
		if (host != NULL) {
			host->PropertiesChanged(host, published, 1, &changed);
		}
		return 0;
	}
#ifdef HAKIOS_IOS27
	if (object == OBJECT_SPEAKER_MUTE) {
		const AudioObjectPropertyAddress changed = { kAudioBooleanControlPropertyValue, kAudioObjectPropertyScopeGlobal, 0 };

		if (size != sizeof(UInt32)) {
			return kAudioHardwareBadPropertySizeError;
		}
		lock_take(__func__);
		muted = *(const UInt32 *)data != 0;
		volume_to_kernel();
		lock_give();
		if (host != NULL) {
			host->PropertiesChanged(host, OBJECT_SPEAKER_MUTE, 1, &changed);
		}
		return 0;
	}
#endif
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_IPAD9)
	if (object == OBJECT_SPEAKER_SOURCE) {
		const UInt32 *items = data, count = size / sizeof(UInt32);
		const AudioObjectPropertyAddress changed = { kAudioSelectorControlPropertyCurrentItem, kAudioObjectPropertyScopeGlobal, 0 };

		if (size == 0 || size % sizeof(UInt32) != 0) {
			return kAudioHardwareBadPropertySizeError;
		}
		for (UInt32 i = 0; i < count; i++) {
			if (items[i] != SPEAKER_SOURCE) {
				say("hakios: audio: Speaker data source " FOURCC_FORMAT " refused (pid %d)\n", FOURCC(items[i]), (int)client);
				return kAudioHardwareIllegalOperationError;
			}
		}
		say("hakios: audio: Speaker data source set to 'ispk' (pid %d, %u items)\n", (int)client, (unsigned)count);
		if (host != NULL) {
			host->PropertiesChanged(host, OBJECT_SPEAKER_SOURCE, 1, &changed);
		}
		return 0;
	}
#endif
	if (object == OBJECT_USB_OUTPUT_SOURCE || object == OBJECT_USB_INPUT_SOURCE ||
	    (object == OBJECT_USB_AUDIO && address->mSelector == kAudioDevicePropertyDataSource)) {
		if (size != sizeof(UInt32))
			return kAudioHardwareBadPropertySizeError;
		lock_take(__func__);
		bool current = local_object(published) == object;
		lock_give();
		if (!current)
			return kAudioHardwareBadObjectError;
		return *(const UInt32 *)data == kAudioDeviceTransportTypeUSB ? 0 : kAudioHardwareIllegalOperationError;
	}
	if (object == OBJECT_CODEC_SOURCE) {
		const UInt32 *items = data, count = size / sizeof(UInt32);
		AudioObjectPropertyAddress changed = { kAudioSelectorControlPropertyCurrentItem, kAudioObjectPropertyScopeGlobal, 0 };

		if (size == 0 || size % sizeof(UInt32) != 0 || count > MIC_SOURCES) {
			return kAudioHardwareBadPropertySizeError;
		}
		for (UInt32 i = 0; i < count; i++) {
			bool known = false;

			for (UInt32 j = 0; j < MIC_SOURCES; j++) {
				known = known || items[i] == mic_sources[j];
			}
			if (!known) {
				return kAudioHardwareIllegalOperationError;
			}
		}
		lock_take(__func__);
		memcpy(mic_selected, items, size);
		mic_selected_count = count;
		lock_give();
		if (host != NULL) {
			host->PropertiesChanged(host, OBJECT_CODEC_SOURCE, 1, &changed);
		}
		return 0;
	}
	if (address->mSelector == kAudioStreamPropertyIsActive) {
		if (size != sizeof(UInt32)) {
			return kAudioHardwareBadPropertySizeError;
		}
		lock_take(__func__);
		if (local_object(published) != object) {
			lock_give();
			return kAudioHardwareBadObjectError;
		}
		inactive[object] = *(const UInt32 *)data == 0;
		lock_give();
		return 0;
	}
	if (address->mSelector == kAudioDevicePropertyNominalSampleRate) {
		return size == sizeof(Float64) && *(const Float64 *)data == HAKIOS_AUDIO_RATE ? 0 : kAudioDeviceUnsupportedFormatError;
	}
	if (size != sizeof(AudioStreamBasicDescription)) {
		return kAudioHardwareBadPropertySizeError;
	} else {
		const AudioStreamBasicDescription *wanted = data;
		lock_take(__func__);
		if (local_object(published) != object) {
			lock_give();
			return kAudioHardwareBadObjectError;
		}
		AudioStreamBasicDescription format = format_of(object, address->mSelector == kAudioStreamPropertyVirtualFormat);
		lock_give();

		if (object != OBJECT_SPEAKER_OUTPUT && object != OBJECT_USB_OUTPUT && object != OBJECT_USB_INPUT) {
			return wanted->mSampleRate == format.mSampleRate && wanted->mFormatID == format.mFormatID &&
			       wanted->mChannelsPerFrame == format.mChannelsPerFrame && wanted->mBitsPerChannel == format.mBitsPerChannel &&
			       (wanted->mFormatFlags & kAudioFormatFlagIsSignedInteger) ? 0 : kAudioDeviceUnsupportedFormatError;
		}
		if (wanted->mSampleRate == format.mSampleRate && wanted->mFormatID == format.mFormatID &&
		    wanted->mChannelsPerFrame == format.mChannelsPerFrame && wanted->mBitsPerChannel == format.mBitsPerChannel &&
		    wanted->mBytesPerFrame == format.mBytesPerFrame && wanted->mFramesPerPacket == format.mFramesPerPacket &&
		    wanted->mBytesPerPacket == format.mBytesPerPacket &&
		    (wanted->mFormatFlags & ~kAudioFormatFlagIsNonMixable) == format.mFormatFlags) {
			return 0;
		}
		say("hakios: audio: %s rejected %s format (%.0f Hz, %u ch, %u bits, flags %#x)\n",
		    object == OBJECT_SPEAKER_OUTPUT ? "Speaker" : "USB Audio",
		    address->mSelector == kAudioStreamPropertyVirtualFormat ? "virtual" : "physical",
		    wanted->mSampleRate, (unsigned)wanted->mChannelsPerFrame, (unsigned)wanted->mBitsPerChannel,
		    (unsigned)wanted->mFormatFlags);
		return kAudioDeviceUnsupportedFormatError;
	}
}

/*
 * The microphone (device "Codec"): /dev/hakios-mic is open while input runs, and the kernel listens
 * only while it is open. Reads never wait; missing data is silence.
 */
static int mic = -1;
static UInt64 mic_frames, mic_heard, mic_short;
static int mic_peak;
#if CODEC_CHANNELS > 1
static struct hakios_mic_beam_delay mic_beam_delay;
#endif

static bool
codec_open(void)
{
	mic = open("/dev/hakios-mic", O_RDONLY | O_NONBLOCK);
	mic_frames = mic_heard = mic_short = 0;
	mic_peak = 0;
#if CODEC_CHANNELS > 1
	hakios_mic_beam_delay_reset(&mic_beam_delay);
#endif
	say("hakios: audio: the microphone is listened to (/dev/hakios-mic: %s)\n", mic < 0 ? strerror(errno) : "open");
	return mic >= 0;
}

static void
codec_close(void)
{
	say("hakios: audio: the microphone stops: %llu.%02llu s asked for, %llu.%02llu s of it from the kernel (peak %d of 32768), "
	    "%llu reads short\n", mic_frames / HAKIOS_AUDIO_RATE, mic_frames % HAKIOS_AUDIO_RATE * 100 / HAKIOS_AUDIO_RATE,
	    mic_heard / HAKIOS_AUDIO_RATE, mic_heard % HAKIOS_AUDIO_RATE * 100 / HAKIOS_AUDIO_RATE, mic_peak, mic_short);
	if (mic >= 0) {
		close(mic);
	}
	mic = -1;
}

static void
codec_read_mono(int16_t *samples, UInt32 frames)
{
	ssize_t got = mic >= 0 ? read(mic, samples, (size_t)frames * 2) : -1;
	UInt32 have = got > 0 ? (UInt32)got / 2 : 0;

	if (have > 0 && mic_heard == 0) {
		say("hakios: audio: the microphone's first samples, %llu.%02llu s after the input started\n",
		    mic_frames / HAKIOS_AUDIO_RATE, mic_frames % HAKIOS_AUDIO_RATE * 100 / HAKIOS_AUDIO_RATE);
	}
	for (UInt32 i = 0; i < have; i++) {
		int v = samples[i] < 0 ? -samples[i] : samples[i];

		mic_peak = v > mic_peak ? v : mic_peak;
	}
	if (have < frames) {
		memset(samples + have, 0, (size_t)(frames - have) * 2);
		mic_short += mic_heard > 0;
	}
	mic_frames += frames;
	mic_heard += have;
}

/* the codec's input: the microphone's samples in each of its CODEC_CHANNELS channels */
static void
codec_read(int16_t *samples, UInt32 frames)
{
#if CODEC_CHANNELS > 1
	int16_t mono[1024];

	for (UInt32 done = 0; done < frames;) {
		UInt32 n = frames - done < 1024 ? frames - done : 1024;

		codec_read_mono(mono, n);
		hakios_mic_beam_delay_expand(&mic_beam_delay, mono, samples + done * CODEC_CHANNELS, n, CODEC_CHANNELS);
		done += n;
	}
#else
	codec_read_mono(samples, frames);
#endif
}

static void
running_changed(AudioObjectID object, bool reopened)
{
	const AudioObjectPropertyAddress changed[] = {
		{ kAudioDevicePropertyDeviceIsRunning, kAudioObjectPropertyScopeGlobal, 0 },
		{ kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal, 0 },
	};

	if (host != NULL) {
		host->PropertiesChanged(host, object, reopened ? 2 : 1, changed);
	}
}

static OSStatus
start_io(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client)
{
	WATCH("StartIO", object, 0);
	lock_take(__func__);
	AudioObjectID published = object;
	object = local_object(published);
	struct device *d = device_of(object);
	bool first, reopened = false;

	say("hakios: audio: StartIO object %u client %u\n", (unsigned)object, (unsigned)client);
	if (d == NULL || object != d->object) {
		lock_give();
		return kAudioHardwareBadObjectError;
	}
	if (object == OBJECT_SPEAKER && d->running == 0 && sink < 0) {
		sink = open(HAKIOS_AUDIO_DEVICE, O_WRONLY | O_NONBLOCK);
#ifdef HAKIOS_IOS27
		if (sink < 0) {
			say("hakios: audio: Speaker StartIO failed (%s: %s)\n", HAKIOS_AUDIO_DEVICE, strerror(errno));
			lock_give();
			return kAudioHardwareNotRunningError;
		}
#endif
		reopened = sink >= 0;
		if (reopened) {
			last_volume_sent = false;
			volume_to_kernel();
		}
	}
	if (object == OBJECT_CODEC && d->running == 0) {
		bool opened = codec_open();
#ifdef HAKIOS_AUDIO_NABU
		if (!opened) {
			lock_give();
			return kAudioHardwareNotRunningError;
		}
#else
		(void)opened;
#endif
	}
	if (object == OBJECT_USB_AUDIO && d->running == 0) {
		struct hakios_usb_audio_info info;
		if (ioctl(usb_sink, HAKIOS_AUDIO_GET_USB_INFO, &info) != 0 ||
		    !info.connected || info.generation != usb_generation) {
			lock_give();
			return kAudioHardwareNotRunningError;
		}
		usb_last_volume_sent = false;
		usb_volume_to_kernel();
	}
	first = d->running++ == 0;
	if (first) {
		if (object == OBJECT_SPEAKER || object == OBJECT_USB_AUDIO) {
			bool usb = object == OBJECT_USB_AUDIO;
			struct hakios_audio_io io = { 1, usb ? usb_generation : 0 };
			int fd = usb ? usb_sink : sink;

			if (fd >= 0 && ioctl(fd, HAKIOS_AUDIO_SET_IO, &io) != 0)
				say("hakios: audio: StartIO power vote failed (%s)\n", strerror(errno));
		}
		d->timestamp = d->anchor = mach_absolute_time();
		d->periods = 0;
		d->seed++;
		d->dma_active = false;
		d->dma_progress_logged = false;
		d->dma_checks = 0;
		if (object == OBJECT_SPEAKER) {
			__atomic_store_n(&d->written, 0, __ATOMIC_RELAXED);
			__atomic_store_n(&d->refused, 0, __ATOMIC_RELAXED);
			__atomic_store_n(&speaker_last_mix, 0, __ATOMIC_RELAXED);
			__atomic_store_n(&speaker_last_dma, 0, __ATOMIC_RELAXED);
			say("hakios: audio: Speaker StartIO client %u (%s: %s)\n",
			    (unsigned)client, HAKIOS_AUDIO_DEVICE, sink < 0 ? strerror(errno) : "open");
		} else if (object == OBJECT_USB_AUDIO) {
			__atomic_store_n(&d->written, 0, __ATOMIC_RELAXED);
			__atomic_store_n(&d->refused, 0, __ATOMIC_RELAXED);
			say("hakios: audio: USB Audio StartIO client %u (%s: %s)\n",
			    (unsigned)client, HAKIOS_USB_AUDIO_DEVICE, usb_sink < 0 ? strerror(errno) : "open");
		}
	}
	lock_give();
	if (first) {
		running_changed(published, reopened);
	}
	return 0;
}

static OSStatus
stop_io(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client)
{
	WATCH("StopIO", object, 0);
	lock_take(__func__);
	AudioObjectID published = object;
	object = local_object(published);
	struct device *d = device_of(object);
	bool last;

	say("hakios: audio: StopIO object %u client %u\n", (unsigned)object, (unsigned)client);
	if (d == NULL || object != d->object) {
		lock_give();
		return published >= USB_OBJECT_FIRST && object == 0 ? 0 : kAudioHardwareBadObjectError;
	}
	last = d->running != 0 && --d->running == 0;
	if (last) {
		if (object == OBJECT_SPEAKER || object == OBJECT_USB_AUDIO) {
			bool usb = object == OBJECT_USB_AUDIO;
			struct hakios_audio_io io = { 0, usb ? usb_generation : 0 };
			int fd = usb ? usb_sink : sink;

			if (fd >= 0 && ioctl(fd, HAKIOS_AUDIO_SET_IO, &io) != 0)
				say("hakios: audio: StopIO power vote failed (%s)\n", strerror(errno));
		}
		if (object == OBJECT_CODEC) {
			codec_close();
		} else if (object == OBJECT_SPEAKER) {
			say("hakios: audio: Speaker StopIO (%llu frames submitted, %llu write failures in frames)\n",
			    __atomic_load_n(&d->written, __ATOMIC_RELAXED), __atomic_load_n(&d->refused, __ATOMIC_RELAXED));
		} else if (object == OBJECT_USB_AUDIO) {
			say("hakios: audio: USB Audio StopIO (%llu frames submitted, %llu write failures in frames)\n",
			    __atomic_load_n(&d->written, __ATOMIC_RELAXED), __atomic_load_n(&d->refused, __ATOMIC_RELAXED));
		}
	}
	lock_give();
	if (last) {
		running_changed(published, false);
	}
	return 0;
}

/* With lock held. A stale DMA snapshot freezes the clock until completions resume. */
static bool
device_dma_time(struct device *d, int fd, const char *name, uint64_t *last_dma)
{
	struct hakios_audio_clock clock;

	if (fd < 0 || ioctl(fd, HAKIOS_AUDIO_GET_CLOCK, &clock) != 0) {
		return d->dma_active;
	}
	if (clock.attached) {
		const char *clock_src = d->object == OBJECT_USB_AUDIO ? "USB SOF" : "ADSP DMA";

		if (clock.host_time <= d->timestamp) {
			return d->dma_active;
		}
		if (!d->dma_active || clock.generation != d->dma_generation) {
			d->dma_active = true;
			d->dma_generation = clock.generation;
			d->periods++;
			d->seed++;
			d->dma_stamp.periods = d->periods;
			d->dma_stamp.residue = 0;
			d->dma_stamp.host = clock.host_time;
			d->dma_first_host = clock.host_time;
			d->dma_first_sample = d->periods * HAKIOS_AUDIO_CLOCK_FRAMES;
			d->dma_next_check = d->dma_first_sample + 10 * HAKIOS_AUDIO_RATE;
			say("hakios: audio: %s clock tracking %s (generation %u, %llu completed frames, host %llu)\n",
			    name, clock_src, (unsigned)clock.generation, (unsigned long long)clock.frames, (unsigned long long)clock.host_time);
		} else if (clock.frames > d->dma_frames) {
			d->dma_stamp.periods = d->periods;
			hakios_zero_stamp_advance(&d->dma_stamp, clock.frames - d->dma_frames, clock.host_time,
			    HAKIOS_AUDIO_CLOCK_FRAMES, ticks_per_frame);
			d->periods = d->dma_stamp.periods;
			if (!d->dma_progress_logged && d->periods >= HAKIOS_AUDIO_RATE / HAKIOS_AUDIO_CLOCK_FRAMES) {
				d->dma_progress_logged = true;
				say("hakios: audio: %s %s clock advanced (sample %.0f, %llu completed frames, host %llu)\n",
				    name, clock_src, (Float64)d->periods * HAKIOS_AUDIO_CLOCK_FRAMES,
				    (unsigned long long)clock.frames, (unsigned long long)clock.host_time);
			}
			UInt64 sample = d->periods * HAKIOS_AUDIO_CLOCK_FRAMES;
			if (sample >= d->dma_next_check && d->dma_checks < 6) {
				double measured = hakios_zero_stamp_ticks_per_frame(d->dma_first_host, d->dma_stamp.host,
				    d->dma_first_sample, sample);

				d->dma_checks++;
				d->dma_next_check = sample + 10 * HAKIOS_AUDIO_RATE;
				say("hakios: audio: %s zero time stamps: %.1f s of samples, %.3f host ticks a frame (timebase %.3f, %.5fx), residue %llu\n",
				    name, (double)(sample - d->dma_first_sample) / HAKIOS_AUDIO_RATE, measured, ticks_per_frame,
				    ticks_per_frame > 0 ? measured / ticks_per_frame : 0, (unsigned long long)d->dma_stamp.residue);
			}
		}
		d->dma_frames = clock.frames;
		d->timestamp = d->dma_stamp.host;
		if (last_dma != NULL) {
			__atomic_store_n(last_dma, mach_absolute_time(), __ATOMIC_RELAXED);
		}
		return true;
	}
	if (d->dma_active) {
		d->dma_active = false;
		d->seed++;
		d->anchor = d->timestamp - (UInt64)(d->periods * ticks_per_frame * HAKIOS_AUDIO_CLOCK_FRAMES);
		say("hakios: audio: %s DMA clock detached, using host clock\n", name);
	}
	return false;
}

static OSStatus
get_zero_time_stamp(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, __unused UInt32 client,
    Float64 *sample_time, UInt64 *host_time, UInt64 *seed)
{
	WATCH("GetZeroTimeStamp", object, 0);
	lock_take(__func__);
	AudioObjectID published = object;
	object = local_object(published);
	struct device *d = device_of(object);
	bool clocked = object == OBJECT_SPEAKER || object == OBJECT_CODEC || object == OBJECT_USB_AUDIO;
	UInt32 period = clocked ? HAKIOS_AUDIO_CLOCK_FRAMES : SOFTWARE_TIMESTAMP_PERIOD;
	Float64 period_ticks = ticks_per_frame * period;

	if (d == NULL || object != d->object) {
		lock_give();
		return kAudioHardwareBadObjectError;
	}
	if (d->anchor == 0) {
		d->timestamp = d->anchor = mach_absolute_time();
		d->seed = 1;
	}
	if (d->running != 0) {
		bool tracked = false;

		if (object == OBJECT_SPEAKER) {
			tracked = device_dma_time(d, sink, "Speaker", &speaker_last_dma);
		} else if (object == OBJECT_CODEC) {
			tracked = device_dma_time(d, mic, "Mic", NULL);
		} else if (object == OBJECT_USB_AUDIO) {
			tracked = device_dma_time(d, usb_sink, "USB Audio", NULL);
		}
		if (!tracked) {
			UInt64 now = mach_absolute_time();
			UInt64 elapsed = now >= d->anchor ? (UInt64)((now - d->anchor) / period_ticks) : 0;

			if (elapsed > d->periods) {
				d->periods = elapsed;
				d->timestamp = d->anchor + (UInt64)(elapsed * period_ticks);
			}
		}
	}
	if (object == OBJECT_SPEAKER && d->running != 0) {
		static Float64 last_sample;
		static UInt64 last_host, last_seed;
		Float64 sample = (Float64)d->periods * period;

		if (d->seed == last_seed && (sample < last_sample || d->timestamp < last_host) && zero_stamp_backwards++ < 8) {
			say("hakios: audio: Speaker zero time stamp went back: sample %.0f -> %.0f, host %llu -> %llu (seed %llu)\n",
			    last_sample, sample, (unsigned long long)last_host, (unsigned long long)d->timestamp,
			    (unsigned long long)d->seed);
		}
		last_sample = sample;
		last_host = d->timestamp;
		last_seed = d->seed;
		__atomic_store_n(&speaker_last_stamp, mach_absolute_time(), __ATOMIC_RELAXED);
	}
	*sample_time = (Float64)d->periods * period;
	*host_time = d->timestamp;
	*seed = d->seed;
	lock_give();
	return 0;
}

static OSStatus
will_do_io_operation(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client,
    UInt32 operation, Boolean *will_do, Boolean *in_place)
{
	lock_take(__func__);
	AudioObjectID published = object;
	object = local_object(published);
	const struct device *d = device_of(object);

	say("hakios: audio: WillDoIOOperation object %u client %u " FOURCC_FORMAT "\n",
	    (unsigned)object, (unsigned)client, FOURCC(operation));
	if (d == NULL || object != d->object) {
		lock_give();
		return kAudioHardwareBadObjectError;
	}
	*will_do = (d->input != 0 && operation == kAudioServerPlugInIOOperationReadInput) ||
	    (d->output != 0 && operation == kAudioServerPlugInIOOperationWriteMix);
	*in_place = true;
	lock_give();
	return 0;
}

static OSStatus
begin_io_operation(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client,
    UInt32 operation, UInt32 frames, __unused const AudioServerPlugInIOCycleInfo *cycle)
{
	if (trace_io) {
		say("hakios: audio: BeginIOOperation object %u client %u " FOURCC_FORMAT " frames %u\n",
		    (unsigned)object, (unsigned)client, FOURCC(operation), (unsigned)frames);
	}
	return 0;
}

static OSStatus
end_io_operation(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, UInt32 client,
    UInt32 operation, UInt32 frames, __unused const AudioServerPlugInIOCycleInfo *cycle)
{
	if (trace_io) {
		say("hakios: audio: EndIOOperation object %u client %u " FOURCC_FORMAT " frames %u\n",
		    (unsigned)object, (unsigned)client, FOURCC(operation), (unsigned)frames);
	}
	return 0;
}

/* WriteMix supplies the physical stream format. /dev/hakios-audio accepts stereo S16. */
static UInt32
speaker_write(const int16_t *samples, UInt32 frames)
{
	if (sink < 0) {
		return 0;
	}
#ifdef HAKIOS_AUDIO_IPAD9
	int16_t stereo[512 * HAKIOS_AUDIO_CHANNELS];
	UInt32 sent = 0;

	while (sent < frames) {
		UInt32 count = frames - sent < 512 ? frames - sent : 512;

		for (UInt32 i = 0; i < count; i++) {
			const int16_t *pair = &samples[(sent + i) * SPEAKER_CHANNELS];
			int32_t l = (int32_t)pair[0] + pair[1];
			int32_t r = (int32_t)pair[2] + pair[3];

			if (l > 32767) l = 32767;
			else if (l < -32768) l = -32768;
			if (r > 32767) r = 32767;
			else if (r < -32768) r = -32768;
			stereo[2 * i] = (int16_t)l;
			stereo[2 * i + 1] = (int16_t)r;
		}
		ssize_t bytes = write(sink, stereo, (size_t)count * HAKIOS_AUDIO_FRAME);
		UInt32 accepted = bytes > 0 ? (UInt32)bytes / HAKIOS_AUDIO_FRAME : 0;

		sent += accepted;
		if (accepted != count) {
			break;
		}
	}
	return sent;
#else
	ssize_t bytes = write(sink, samples, (size_t)frames * HAKIOS_AUDIO_FRAME);

	return bytes > 0 ? (UInt32)bytes / HAKIOS_AUDIO_FRAME : 0;
#endif
}

/*
 * Haptics (one-channel waveforms) go to /dev/hakios-haptic (bsd/dev/board/haptic.c, haptic=5).
 * Darwin uses this device only because the device tree marks the haptics closed-loop
 * (mkidentity.py).
 */
static int haptic = -1;
static unsigned haptic_said;

static void
actuator_write(const int16_t *samples, UInt32 frames)
{
	int peak = 0;

	for (UInt32 i = 0; i < frames; i++) {
		int v = samples[i] < 0 ? -samples[i] : samples[i];

		peak = v > peak ? v : peak;
	}
	if (haptic == -1) {
		haptic = open("/dev/hakios-haptic", O_WRONLY | O_NONBLOCK);
		haptic = haptic >= 0 ? haptic : -2;
	}
	if (haptic >= 0) {
		(void)write(haptic, samples, (size_t)frames * 2);
	}
	if (peak > 0 && haptic_said < 12) {
		haptic_said++;
		say("hakios: audio: the actuator plays: %u frames, peak %d of 32768%s\n", (unsigned)frames, peak,
		    haptic >= 0 ? "" : " (no /dev/hakios-haptic: not felt)");
	}
}

static OSStatus
do_io_operation(__unused AudioServerPlugInDriverRef driver, AudioObjectID object, AudioObjectID stream,
    UInt32 client, UInt32 operation, UInt32 frames, __unused const AudioServerPlugInIOCycleInfo *cycle, void *buffer,
    __unused void *secondary)
{
	WATCH("DoIOOperation", object, operation);
	bool usb = object >= USB_OBJECT_FIRST;
	if (!usb && stream >= OBJECT_USB_AUDIO && stream <= OBJECT_USB_INPUT)
		return kAudioHardwareBadObjectError;
	if (usb) {
		lock_take(__func__);
		object = local_object(object);
		stream = local_object(stream);
	}
	struct device *d = device_of(stream);

	if (trace_io) {
		say("hakios: audio: DoIOOperation object %u stream %u client %u " FOURCC_FORMAT " frames %u\n",
		    (unsigned)object, (unsigned)stream, (unsigned)client, FOURCC(operation), (unsigned)frames);
	}
	if (d == NULL || object != d->object || stream == object) {
		if (usb)
			lock_give();
		return kAudioHardwareBadObjectError;
	}
	if (operation == kAudioServerPlugInIOOperationReadInput && stream == OBJECT_CODEC_INPUT) {
		codec_read(buffer, frames);
	} else if (operation == kAudioServerPlugInIOOperationReadInput && stream == OBJECT_USB_INPUT) {
		size_t want_bytes = (size_t)frames * 2 * d->input_channels;
		ssize_t got = usb_sink >= 0 ? read(usb_sink, buffer, want_bytes) : -1;
		size_t have_bytes = got > 0 ? (size_t)got : 0;
		if (have_bytes < want_bytes) {
			memset((uint8_t *)buffer + have_bytes, 0, want_bytes - have_bytes);
		}
	} else if (operation == kAudioServerPlugInIOOperationReadInput && stream == d->input) {
		memset(buffer, 0, (size_t)frames * 2 * d->input_channels);
	} else if (operation == kAudioServerPlugInIOOperationWriteMix && stream == OBJECT_ACTUATOR_OUTPUT) {
		actuator_write(buffer, frames);
	} else if (operation == kAudioServerPlugInIOOperationWriteMix && stream == OBJECT_USB_OUTPUT) {
		ssize_t bytes = usb_sink >= 0 ? write(usb_sink, buffer, (size_t)frames * HAKIOS_AUDIO_FRAME) : -1;
		UInt32 sent = bytes > 0 ? (UInt32)bytes / HAKIOS_AUDIO_FRAME : 0;

		if (sent != 0 && __atomic_fetch_add(&d->written, sent, __ATOMIC_RELAXED) == 0) {
			say("hakios: audio: USB Audio WriteMix submitted %u frames (48 kHz stereo S16)\n",
			    (unsigned)sent);
		}
		__atomic_fetch_add(&d->refused, frames - sent, __ATOMIC_RELAXED);
	} else if (operation == kAudioServerPlugInIOOperationWriteMix && stream == OBJECT_SPEAKER_OUTPUT) {
		__atomic_store_n(&speaker_last_mix, mach_absolute_time(), __ATOMIC_RELAXED);
		if (!speaker_output_selected())
			return 0;
		UInt32 sent = speaker_write(buffer, frames);

		if (sent != 0 && __atomic_fetch_add(&d->written, sent, __ATOMIC_RELAXED) == 0) {
			say("hakios: audio: Speaker WriteMix submitted %u frames (%u HAL channels to 48 kHz stereo S16)\n",
			    (unsigned)sent, SPEAKER_CHANNELS);
		}
		__atomic_fetch_add(&d->refused, frames - sent, __ATOMIC_RELAXED);
	}
	if (usb)
		lock_give();
	return 0;
}

static void
watch_calls(uint64_t now)
{
	for (unsigned i = 0; i < WATCH_SLOTS; i++) {
		struct watch_slot *s = &watch_slots[i];
		uint64_t since = __atomic_load_n(&s->since, __ATOMIC_ACQUIRE);
		uint64_t said = __atomic_load_n(&s->said_at, __ATOMIC_RELAXED);
		const char *holder = __atomic_load_n(&lock_holder, __ATOMIC_RELAXED);
		const char *what = s->what;
		AudioObjectID object = s->object;
		UInt32 selector = s->selector;
		uint64_t thread = s->thread;

		if (since == 0 || since == UINT64_MAX || now <= since || ticks_to_ms(now - since) < WATCH_CALL_MS) {
			continue;
		}
		if ((said != 0 && ticks_to_ms(now - said) < WATCH_CALL_AGAIN_MS) ||
		    __atomic_load_n(&s->since, __ATOMIC_ACQUIRE) != since) {
			continue;
		}
		say("hakios: audio: %s object %u " FOURCC_FORMAT " on thread %llu has not returned for %llu ms "
		    "(the plug-in lock: %s, %llu ms)\n", what, (unsigned)object, FOURCC(selector), (unsigned long long)thread,
		    (unsigned long long)ticks_to_ms(now - since), holder != NULL ? holder : "free",
		    (unsigned long long)(holder != NULL ? ms_since(__atomic_load_n(&lock_since, __ATOMIC_RELAXED)) : 0));
		__atomic_store_n(&s->said_at, now, __ATOMIC_RELEASE);
	}
}

static void
watch_io(uint64_t now)
{
	static bool mix_stalled, clock_stalled;
	static uint64_t mix_stall_from, clock_stall_from;
	const struct device *d = device_of(OBJECT_SPEAKER);
	uint64_t mix = __atomic_load_n(&speaker_last_mix, __ATOMIC_RELAXED);
	uint64_t stamp = __atomic_load_n(&speaker_last_stamp, __ATOMIC_RELAXED);
	uint64_t dma = __atomic_load_n(&speaker_last_dma, __ATOMIC_RELAXED);
	bool running = d != NULL && __atomic_load_n(&d->running, __ATOMIC_RELAXED) != 0;
	bool dma_active = d != NULL && __atomic_load_n(&d->dma_active, __ATOMIC_RELAXED);
	uint64_t frames = d != NULL ? __atomic_load_n(&d->dma_frames, __ATOMIC_RELAXED) : 0;

	if (mix_stalled && (!running || mix != mix_stall_from)) {
		say("hakios: audio: Speaker IO %s after %llu ms without a WriteMix\n", running ? "resumed" : "stopped",
		    (unsigned long long)ticks_to_ms((running && mix > mix_stall_from ? mix : now) - mix_stall_from));
		mix_stalled = false;
	}
	if (running && mix != 0 && !mix_stalled && now > mix && ticks_to_ms(now - mix) >= WATCH_MIX_MS) {
		say("hakios: audio: Speaker IO stalled: no WriteMix for %llu ms; zero time stamp asked %llu ms ago, DMA clock %s, "
		    "last advanced %llu ms ago at %llu completed frames\n", (unsigned long long)ticks_to_ms(now - mix),
		    (unsigned long long)ms_since(stamp), dma_active ? "tracked" : "not tracked", (unsigned long long)ms_since(dma),
		    (unsigned long long)frames);
		mix_stalled = true;
		mix_stall_from = mix;
	}
	if (clock_stalled && (!running || !dma_active || dma != clock_stall_from)) {
		say("hakios: audio: Speaker DMA clock %s after %llu ms without a completion (%llu completed frames)\n",
		    running && dma_active ? "resumed" : "let go",
		    (unsigned long long)ticks_to_ms((dma > clock_stall_from ? dma : now) - clock_stall_from),
		    (unsigned long long)frames);
		clock_stalled = false;
	}
	if (running && dma_active && dma != 0 && !clock_stalled && now > dma && ticks_to_ms(now - dma) >= WATCH_CLOCK_MS) {
		say("hakios: audio: Speaker DMA clock stalled: no completion for %llu ms (%llu completed frames); zero time "
		    "stamps held, last WriteMix %llu ms ago\n", (unsigned long long)ticks_to_ms(now - dma),
		    (unsigned long long)frames, (unsigned long long)ms_since(mix));
		clock_stalled = true;
		clock_stall_from = dma;
	}
}

static void
watch_usb(bool notify)
{
	struct hakios_usb_audio_info info;
	uint64_t now, retry_delay;
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	bool speaker_route_changed = false;
	static const AudioObjectPropertyAddress speaker_changed[] = {
		{ kAudioDevicePropertyDeviceIsAlive, kAudioObjectPropertyScopeGlobal, 0 },
		{ kAudioDevicePropertyAllowsAutoRoute, kAudioObjectPropertyScopeGlobal, 0 },
		{ kAudioDevicePropertyDeviceCanBeDefaultDevice, kAudioObjectPropertyScopeOutput, 0 },
		{ kAudioDevicePropertyDeviceCanBeDefaultSystemDevice, kAudioObjectPropertyScopeOutput, 0 },
	};
#endif
	static const AudioObjectPropertyAddress devlist_changed[2] = {
		{ kAudioPlugInPropertyDeviceList, kAudioObjectPropertyScopeGlobal, 0 },
		{ kAudioObjectPropertyOwnedObjects, kAudioObjectPropertyScopeGlobal, 0 },
	};

	lock_take(__func__);
	if (usb_sink < 0) {
		usb_sink = open(HAKIOS_USB_AUDIO_DEVICE, O_RDWR | O_NONBLOCK);
		if (usb_sink < 0) {
			lock_give();
			return;
		}
	}
	if (ioctl(usb_sink, HAKIOS_AUDIO_GET_USB_INFO, &info) != 0) {
		lock_give();
		return;
	}

	bool was_connected = usb_connected;
	bool now_connected = info.connected != 0 && info.has_output != 0;
	if (info.generation == usb_generation && now_connected == usb_connected)
		goto deliver;
	usb_generation = info.generation;
	if (!was_connected && !now_connected)
		goto deliver;
	__atomic_store_n(&usb_connected, now_connected, __ATOMIC_RELEASE);
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	speaker_route_changed = notify && was_connected != now_connected;
#endif
	usb_device = (struct device){
		.object = OBJECT_USB_AUDIO,
		.uid = CFSTR("HakiosUSBAudio"),
		.output = now_connected ? OBJECT_USB_OUTPUT : 0,
		.output_channels = HAKIOS_AUDIO_CHANNELS,
		.input = now_connected && info.has_input ? OBJECT_USB_INPUT : 0,
		.input_channels = now_connected && info.has_input ? 1 : 0,
	};
	inactive[OBJECT_USB_OUTPUT] = inactive[OBJECT_USB_INPUT] = false;
	if (usb_name_cf != NULL) {
		CFRelease(usb_name_cf);
		usb_name_cf = NULL;
	}
	if (usb_uid_cf != NULL) {
		CFRelease(usb_uid_cf);
		usb_uid_cf = NULL;
	}
	if (usb_model_uid_cf != NULL) {
		CFRelease(usb_model_uid_cf);
		usb_model_uid_cf = NULL;
	}
#ifdef HAKIOS_IOS27
	if (usb_location_cf != NULL) {
		CFRelease(usb_location_cf);
		usb_location_cf = NULL;
	}
#endif
	if (now_connected) {
		usb_object_base = usb_object_next(usb_object_base);
		char uid_buf[64], model_buf[48];
		const char *label = info.name[0] != '\0' ? info.name : "USB Audio";

		usb_name_cf = CFStringCreateWithCString(NULL, label, kCFStringEncodingUTF8);
		snprintf(uid_buf, sizeof(uid_buf), "HakiosUSBAudio-%08x-%u",
		    (unsigned)info.vid_pid, (unsigned)info.generation);
		snprintf(model_buf, sizeof(model_buf), "HakiosUSBAudio-%08x", (unsigned)info.vid_pid);
		usb_uid_cf = CFStringCreateWithCString(NULL, uid_buf, kCFStringEncodingUTF8);
		usb_model_uid_cf = CFStringCreateWithCString(NULL, model_buf, kCFStringEncodingUTF8);
		usb_last_volume_sent = false;
		usb_volume_to_kernel();
		say("hakios: audio: USB audio published: \"%s\" (uid %s, out=%u in=%u)\n",
		    label, uid_buf, (unsigned)info.has_output, (unsigned)info.has_input);
	} else if (was_connected) {
		say("hakios: audio: USB audio removed (gen=%u)\n", (unsigned)info.generation);
	}
	usb_notice = (struct usb_device_notice){
		.generation = usb_generation,
		.object = now_connected ? usb_object_base : 0,
		.attempts_left = notify ? USB_NOTIFY_ATTEMPTS : 0,
	};
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	usb_route = (struct usb_route_notice){ .attempts_left = USB_NOTIFY_ATTEMPTS };
#endif

deliver:
	now = mach_absolute_time();
	retry_delay = ms_to_ticks(2000);
	bool notify_host = host != NULL && usb_notice_begin(&usb_notice, now, retry_delay);
	unsigned attempt = USB_NOTIFY_ATTEMPTS - usb_notice.attempts_left;
	unsigned generation = usb_notice.generation;
	AudioObjectID usb_id = usb_notice.object;
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	bool route_pending = notify && usb_route.attempts_left != 0 && now >= usb_route.retry_at;
#endif
	lock_give();

	if (notify_host) {
		OSStatus status = host->PropertiesChanged(host, OBJECT_PLUGIN, 2, devlist_changed);

		lock_take(__func__);
		bool current = usb_notice.generation == generation && usb_notice.object == usb_id;
		if (current)
			usb_notice.delivered = status == 0;
		bool list_read = current && usb_notice.list_read;
		bool uid_read = current && usb_notice.uid_read;
		lock_give();
		say("hakios: audio: USB dev# / ownd gen=%u object=%u attempt=%u status=%d list=%u uid=%u\n",
		    generation, (unsigned)usb_id, attempt, (int)status, (unsigned)list_read, (unsigned)uid_read);
	}
#if defined(HAKIOS_IOS27) && defined(HAKIOS_AUDIO_NABU)
	if (speaker_route_changed && host != NULL) {
		OSStatus status = host->PropertiesChanged(host, OBJECT_SPEAKER,
		    sizeof(speaker_changed) / sizeof(speaker_changed[0]), speaker_changed);
		say("hakios: audio: speaker output %s (USB gen=%u, status=%d)\n",
		    now_connected ? "unavailable" : "available", generation, (int)status);
	}
	if (!route_pending)
		return;

	bool listener_ready = usb_route_listener_ready();
	CFStringRef expected = NULL;
	lock_take(__func__);
	if (usb_notice.generation != generation || usb_notice.object != usb_id ||
	    !usb_route_notice_begin(&usb_route, listener_ready, mach_absolute_time(), retry_delay)) {
		lock_give();
		return;
	}
	if (usb_id != 0)
		expected = CFRetain(usb_uid_cf != NULL ? usb_uid_cf : usb_device.uid);
	lock_give();
	if (refresh_usb_route(generation, expected)) {
		lock_take(__func__);
		if (usb_notice.generation == generation && usb_notice.object == usb_id)
			usb_route.attempts_left = 0;
		lock_give();
	}
	if (expected != NULL)
		CFRelease(expected);
#endif
}

static void *
watch_thread(__unused void *arg)
{
	uint64_t period = ms_to_ticks(WATCH_PERIOD_MS), next = mach_absolute_time() + period;

	pthread_setname_np("hakios.audio.watch");
	pthread_set_qos_class_self_np(QOS_CLASS_USER_INTERACTIVE, 0);
	for (;;) {
		uint64_t now;

		mach_wait_until(next);
		now = mach_absolute_time();
		if (now > next && ticks_to_ms(now - next) >= WATCH_LATE_MS) {
			say("hakios: audio: the plug-in's watcher woke %llu ms late: audiomxd was not run\n",
			    (unsigned long long)ticks_to_ms(now - next));
		}
		watch_calls(now);
		watch_io(now);
		watch_usb(true);
		next = now + period;
	}
	return NULL;
}

static void
watch_start(void)
{
	static bool started;
	pthread_attr_t attr;
	pthread_t thread;
	int error;

	if (started) {
		return;
	}
	started = true;
	pthread_attr_init(&attr);
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	error = pthread_create(&thread, &attr, watch_thread, NULL);
	pthread_attr_destroy(&attr);
	say("hakios: audio: the plug-in's watcher %s (calls over %u ms, lock waits over %u ms, IO gaps over %u ms, DMA clock "
	    "gaps over %u ms)\n", error == 0 ? "runs" : strerror(error), WATCH_CALL_MS, WATCH_LOCK_MS, WATCH_MIX_MS,
	    WATCH_CLOCK_MS);
}

static AudioServerPlugInDriverInterface interface = {
	NULL, query_interface, add_ref, release, initialize, create_device, destroy_device, add_device_client, device_client,
	configuration_change, configuration_change, has_property, is_property_settable, get_property_data_size,
	get_property_data, set_property_data, start_io, stop_io, get_zero_time_stamp, will_do_io_operation,
	begin_io_operation, do_io_operation, end_io_operation,
};
static AudioServerPlugInDriverInterface *driver = &interface;

/* The factory named in the bundle's Info.plist. */
void *
HakiosAudio_Create(__unused CFAllocatorRef allocator, CFUUIDRef type)
{
	return CFEqual(type, kAudioServerPlugInTypeUUID) ? &driver : NULL;
}
