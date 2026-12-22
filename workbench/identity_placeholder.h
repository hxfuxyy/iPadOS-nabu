#ifndef WORKBENCH_IDENTITY_PLACEHOLDER_H
#define WORKBENCH_IDENTITY_PLACEHOLDER_H
struct identity_prop { const char *name; unsigned offset, length; };
#define IDENTITY_PLATFORM_NAME "unknown"
#define IDENTITY_SCREEN_WIDTH 1125
#define IDENTITY_SCREEN_HEIGHT 2436
#define IDENTITY_SCREEN_SCALE 3
static const struct identity_prop identity_root[] = { { "hakios-placeholder", 0, 0 } };
static const unsigned char identity_root_data[] = { 0 };
static const struct identity_prop identity_product[] = { { "hakios-placeholder", 0, 0 } };
static const unsigned char identity_product_data[] = { 0 };
static const struct identity_prop identity_haptics[] = { { "hakios-placeholder", 0, 0 } };
static const unsigned char identity_haptics_data[] = { 0 };
static const struct identity_prop identity_camera[] = { { "hakios-placeholder", 0, 0 } };
static const unsigned char identity_camera_data[] = { 0 };
#endif
