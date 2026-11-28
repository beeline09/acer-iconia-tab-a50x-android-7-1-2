# Camera of the Acer Iconia Tab A500/A501 on Android 7.1

The sensors of the tablet (rear MT9P111 with the AD5820 focuser, front MT9D115)
are served by the camera HAL module of the Acer ICS firmware through the
`camera.tegra` wrapper (`device/samsung/p4-common/camera`).

## Files of the firmware

| File | Purpose |
| --- | --- |
| `system/lib/hw/camera.tegra.so` | wrapper: loads the HAL below and adapts it to the framework |
| `system/lib/hw/camera.vendor.tegra.so` | the HAL of the Acer ICS firmware (proprietary) |
| `system/lib/libcamerahal_shim.so` | `CameraHalShim.cpp` of this directory |
| `system/lib/libmedia_shim.so` | `media_shim.cpp` of this directory |
| `system/lib/libutils_shim.so`, `libgui_shim.so` | `device/samsung/p4-common/libshims` |
| `system/etc/nvcamera.conf` | sensors of the tablet for the HAL |
| `system/etc/init/picasso-camera.rc` | `LD_SHIM_LIBS` and `/dev/tegra_avpchannel` |
| `system/etc/firmware/nvrm_avp.bin`, `nvmm_*.axf` | software of the AVP coprocessor |

## How it works

* The HAL and its NVIDIA libraries are built against Android 4.0 and are
  linked with the compatibility shims listed in `LD_SHIM_LIBS`
  (`bionic/linker`: the second library of a pair joins the dependency group
  of the first one). The variable is read by the linker once per process,
  so `picasso-camera.rc` exports it globally.
* The HAL constructs objects of libutils classes in its own code and then
  calls the system implementation on them. Since Android 6 `VectorImpl` has
  another set of virtual functions, so a `CameraParameters` object built by
  the HAL lost its entries and the HAL rejected every `setParameters`.
  `libcamerahal_shim` is loaded together with the HAL and redirects the HAL's
  references to the `CameraParameters` methods to wrappers that give the
  object the vtable pointer of the system implementation first.
* `libmedia_shim` provides the audio interface signatures of Android 4.0
  that `libnvomx.so` is linked against.
* The HAL does not set a still image format by itself and rejects a
  parameter set without one; the wrapper adds `picture-format=jpeg` when the
  framework passes the parameters back unchanged. The wrapper also answers
  the focus move callback command, which the HAL of Android 4.0 does not
  know, and does not hand an incompletely opened device to the framework.
* The HAL keeps the preview buffers it dequeues first and hands them back
  through its window; the end of stream reaches it only with a buffer that
  comes out of its graph. Two things break this: after a still capture the
  framework sets the preview window again, and the HAL then allocates the
  preview buffers a second time and fails; and the system camera application
  releases its preview surface before the camera, so the window stopped
  taking buffers and the HAL waited for the end of stream and for the
  disabling of its ports with a 10 second timeout each. The wrapper therefore
  hands the HAL a proxy window of its own (`PreviewProxy` in `CameraWrapper.cpp`)
  and only swaps the window of the framework behind it. Buffers the window of
  the framework no longer takes are kept by the proxy and handed out again.
* The HAL lists the torch mode for the rear camera, but the tablet has no
  flash unit, so the wrapper removes the mode from the parameters.
* Video: the recorder of Android 7 asks the HAL to deliver the recording
  frames as graphic buffers (`store_meta_data_in_buffers`). The HAL answers
  "ok" and keeps delivering pixel data (planar YUV 4:2:0, width x height x
  1.5 bytes), which the encoder then rejects ("Unsupported metadata type").
  The wrapper refuses the request, and the recorder uses the pixel data
  instead. It also no longer passes the recorder's buffer count and format
  commands to the HAL, which knows neither.
* Video: `TARGET_HAS_LEGACY_CAMERA_HAL1` of p4-common makes the recorder of
  the platform expect graphic buffers regardless of what the HAL answers
  (`CAMCORDER_GRALLOC_SOURCE` in `libstagefright`). The patch of
  `frameworks/av` adds `TARGET_CAMCORDER_GRALLOC_SOURCE` for that; picasso
  sets it to `false` in `BoardConfig.mk` and keeps the flag itself, because
  it also keeps the camera service inside mediaserver.
* Video: Tegra 2 has no hardware video encoder (the software of the AVP
  coprocessor has decoders and a JPEG encoder only), so video is encoded in
  software. The normal speed preset of the H.264 encoder makes 5 frames per
  second at 640x480 without NEON; picasso selects the fastest one
  (`TARGET_SW_AVC_ENC_FASTEST`: no intra 4x4, no half-pel motion search, no
  deblocking), which makes 10 to 15 depending on the scene, while the camera
  delivers about 15.
* Video: the recorder queued the frames the encoder did not keep up with and
  discarded the queue when the recording stopped, so the end of the recording
  was cut off. The patch of `frameworks/av` makes it drop the older waiting
  frames instead (`kMaxQueuedVideoBuffers` in `MediaCodecSource.cpp`), and
  the video track covers the whole recording.
* Video: the camcorder profiles of the device are in
  `device/acer/picasso/media/` (`media_profiles.xml`): the top profiles of
  both cameras record at 640x480, and H.264 is declared up to 640x480 as
  well, the resolution the encoder keeps up with. The profiles keep H.264:
  because the software MPEG-4 encoder of the platform does not initialize at
  640x480.
* The camera service opens both cameras at boot (flash unit check), and
  every client that lists the cameras opens them as well (the framework
  takes the parameters of a HAL1 camera from an open device). Each open
  starts the software of the AVP coprocessor. Two defects of its driver made
  mediaserver hang in state D about once in eight boots; both are fixed in
  `kernel/acer/picasso/drivers/media/platform/tegra/avp`:
  * `avp_init()` reset the coprocessor and enabled its mailbox interrupt
    before `avp_svc_start()` created the port the coprocessor connects to.
    The connect request arrives about 10 ms after the reset and was refused
    while the port did not exist yet ("remote requested unknown port
    'RPC_CPU_PORT'"); it is not repeated, and the service thread waited for
    the peer forever. The port is created before the reset now.
  * `trpc_close()` woke only the waiters of the peer endpoint, not those of
    the endpoint being closed, so `kthread_stop()` in `avp_svc_stop()` never
    returned while the service thread was still waiting for a peer. The
    endpoint's own waiters are woken now and see the closed port.
* The HAL lists its sensors in `nvcamera.conf` by device node names of the
  kernel drivers of the sensors.
* Opening a camera starts the NvMM service on the AVP coprocessor. The
  kernel loads its software with `request_firmware()` by the names the
  libraries ask for (`nvrm_avp.bin`, `nvmm_manager.axf`, ...), and
  `libnvavp.so` opens `/dev/tegra_avpchannel`, while the AVP driver is
  registered as `tegra_avp`.
* The NVIDIA OMX plugin (`libstagefrighthw`) is not installed: on Android 7
  its decoder components corrupt the heap of mediaserver as soon as they
  are probed. Software codecs of the platform are used instead.

## Extracting the HAL

The HAL is optional in the same way as the sensors and GPS HALs: it is not
kept in the repository. Take it from the stock Acer firmware for the A500/A501
(the file is also present in recovery images of CyanogenMod 12.1 for these
tablets), check the fingerprint and pull it with `extract-blobs.sh`, which
expects it at `lib/hw/camera.vendor.tegra.so`:

    MD5 00f9060304558bf910f46bc0a4572009, 216944 bytes
    module id=camera, name="NVIDIA Development Platform Camera HAL"

## State

Both cameras take photos and record video in the system camera application.
The HAL delivers the JPEG (2592x1944 from the rear camera, 1600x1200 from
the front one), the preview continues after a capture, and the camera is
released within a fraction of a second after the application closes it or
is stopped. Video is recorded at 640x480 in software: about 15 frames per
second with a scene that is easy to encode and about 10 with a detailed one,
and the video track covers the whole recording. Hardware video decoding is
not available.

The rear sensor did not start streaming once when its camera was opened for
recording right after the front one: the HAL logged "NvMMCamera timeout",
`startRecording()` failed, and the application showed its camera error
dialog. Opening the camera again worked (seen once in fifteen openings).
