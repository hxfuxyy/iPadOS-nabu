# Venus decoder adapter

`HakiosVTCopyH264AnnexB` converts one H.264 sample from CoreMedia to Annex B, with optional SPS and PPS from the format description. The caller supplies the destination and its capacity. `HakiosVTCopyProbeFrame` reads the kernel probe's fixed 128×128 NV12 frame from the root-readable `/dev/hakios-venus` and returns a retained CoreVideo pixel buffer.

The streaming adapter needs a kernel interface for submitting access units and returning frames with timestamps, a session lifecycle, and a decoder registration path for the target iPadOS release. Test those together in the media processes that select the decoder for Safari and Photos. YouTube also requires checking codec selection.

## Verification

Compile against an iPhoneOS SDK with `make -C components/videotoolbox check`. Set `SDKROOT` explicitly when the SDK is available outside Xcode.

Boot nabu with the existing `venus=2` setting and the stock Venus split firmware. Check the boot log for `LOAD_RESOURCES_DONE` (0x221001), `START_DONE` (0x221002), `EMPTY_BUFFER_DONE`, `FILL_BUFFER_DONE` stream 1, the verified NV12 message, and PAS/SMMU cleanup. The node should then return 24,576 bytes to root. The 128×128 frame has a red left half and a blue right half. With the adapter linked into a privileged test process, call `HakiosVTCopyProbeFrame` and check for a two-plane video-range NV12 buffer.
