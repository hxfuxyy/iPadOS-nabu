/* HakiOS non-journaled, unencrypted HFS+ configuration. */
#ifndef HAKIOS_HFS_CONFIG_H
#define HAKIOS_HFS_CONFIG_H
#define _hfs_config_ 1
#undef HFS_COMPRESSION
#define HFS_COMPRESSION 1
#undef QUOTA
#define QUOTA 0
#undef CONFIG_PROTECT
#define CONFIG_PROTECT 0
#undef CONFIG_SECLUDED_RENAME
#define CONFIG_SECLUDED_RENAME 0
#undef CONFIG_HFS_DIRLINK
#define CONFIG_HFS_DIRLINK 1
#undef CONFIG_SEARCHFS
#define CONFIG_SEARCHFS 0
#undef FIFO
#define FIFO 1
#undef NAMEDSTREAMS
#define NAMEDSTREAMS 1
#endif
