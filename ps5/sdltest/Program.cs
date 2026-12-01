// MDK PS5 step E3: SDL3 from C# on the console. Opens SDL's PS5 display,
// a GPU device on Vulkan (RADV) and a swapchain, then clears the screen every
// frame: the colour drifts with time, the left stick and triggers tint it, and
// a held face button picks a solid colour (Cross green, Circle red, Square
// blue, Triangle yellow). A soft tone plays while Cross is held (audio).
// Everything is logged to /app0/sdltest.log; frame rate once a second.
// Close it from the PS button.

using System.Diagnostics;
using System.Runtime.InteropServices;
using SDL;
using static SDL.SDL3;

static unsafe class SdlTest
{
    static StreamWriter? log;
    static readonly Stopwatch clock = Stopwatch.StartNew();

    static void Log(string line)
    {
        log?.WriteLine($"[{clock.Elapsed.TotalMilliseconds,9:F1} ms] {line}");
        log?.Flush();
    }

    static string Error() => SDL_GetError() ?? "";

    // SDL's own log, into sdltest.log (SDL's GPU code explains a refused driver there).
    [DllImport("SDL3", EntryPoint = "SDL_SetLogOutputFunction")]
    static extern void SetLogOutputFunction(delegate* unmanaged<IntPtr, int, int, byte*, void> callback, IntPtr userdata);
    [DllImport("SDL3", EntryPoint = "SDL_SetLogPriorities")]
    static extern void SetLogPriorities(int priority);
    const int LogPriorityVerbose = 2;

    // vkdiag.c: what the linked Vulkan driver reports, in SDL's terms.
    [DllImport("mdkdiag", EntryPoint = "mdk_vk_report")]
    static extern int VkReport(byte* buffer, int size);

    [UnmanagedCallersOnly]
    static void SdlLog(IntPtr userdata, int category, int priority, byte* message)
    {
        Log($"SDL[{category}/{priority}] {Marshal.PtrToStringUTF8((IntPtr)message)}");
    }

    static SDL_GPUDevice* CreateDevice(bool optionalFeatures)
    {
        var properties = SDL_CreateProperties();
        SDL_SetStringProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_NAME_STRING, "vulkan");
        SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_SHADERS_SPIRV_BOOLEAN, true);
        SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_DEBUGMODE_BOOLEAN, false);
        SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_VERBOSE_BOOLEAN, true);
        if (!optionalFeatures)
        {
            SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_DEPTH_CLAMPING_BOOLEAN, false);
            SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_CLIP_DISTANCE_BOOLEAN, false);
            SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_INDIRECT_DRAW_FIRST_INSTANCE_BOOLEAN, false);
            SDL_SetBooleanProperty(properties, SDL_PROP_GPU_DEVICE_CREATE_FEATURE_ANISOTROPY_BOOLEAN, false);
        }
        var device = SDL_CreateGPUDeviceWithProperties(properties);
        SDL_DestroyProperties(properties);
        return device;
    }

    static int Main()
    {
        log = new StreamWriter(new FileStream("/app0/sdltest.log", FileMode.Create, FileAccess.Write, FileShare.Read));
        Log("MDK PS5 sdltest 4");
        try
        {
            Run();
        }
        catch (Exception e)
        {
            Log($"FAIL {e.GetType().Name}: {e.Message}\n{e.StackTrace}");
        }
        while (true)
        {
            Thread.Sleep(1000);
        }
    }

    static void Run()
    {
        SetLogOutputFunction(&SdlLog, IntPtr.Zero);
        SetLogPriorities(LogPriorityVerbose);
        int major = 0, minor = 0, micro = 0;
        int version = SDL_GetVersion();
        major = version / 1000000; minor = version / 1000 % 1000; micro = version % 1000;
        Log($"SDL {major}.{minor}.{micro}");

        if (!SDL_Init(SDL_InitFlags.SDL_INIT_VIDEO | SDL_InitFlags.SDL_INIT_EVENTS | SDL_InitFlags.SDL_INIT_GAMEPAD))
        {
            Log($"FAIL SDL_Init: {Error()}");
            return;
        }
        Log("SDL_Init: OK (video, events, gamepad)");

        var window = SDL_CreateWindow("MDK PS5 sdltest", 1920, 1080, SDL_WindowFlags.SDL_WINDOW_FULLSCREEN);
        if (window == null)
        {
            Log($"FAIL SDL_CreateWindow: {Error()}");
            return;
        }
        int w = 0, h = 0;
        SDL_GetWindowSize(window, &w, &h);
        Log($"window: {w}x{h}");

        var report = new byte[65536];
        fixed (byte* buffer = report)
        {
            int rc = VkReport(buffer, report.Length);
            foreach (var line in Marshal.PtrToStringUTF8((IntPtr)buffer)!.Split('\n', StringSplitOptions.RemoveEmptyEntries))
            {
                Log($"vk: {line}");
            }
            Log($"vk: report done ({rc})");
        }

        var device = CreateDevice(optionalFeatures: true);
        if (device == null)
        {
            Log($"SDL_CreateGPUDevice (all features) refused: {Error()}");
            device = CreateDevice(optionalFeatures: false);
            if (device == null)
            {
                Log($"FAIL SDL_CreateGPUDevice (optional features off too): {Error()}");
                return;
            }
            Log("SDL_CreateGPUDevice: OK only with the optional features off");
        }
        var deviceProperties = SDL_GetGPUDeviceProperties(device);
        Log($"GPU device: driver {SDL_GetGPUDeviceDriver(device)}, " +
            $"{SDL_GetStringProperty(deviceProperties, SDL_PROP_GPU_DEVICE_NAME_STRING, "?")}, " +
            $"{SDL_GetStringProperty(deviceProperties, SDL_PROP_GPU_DEVICE_DRIVER_VERSION_STRING, "?")}");

        if (!SDL_ClaimWindowForGPUDevice(device, window))
        {
            Log($"FAIL SDL_ClaimWindowForGPUDevice: {Error()}");
            return;
        }
        Log($"swapchain: format {SDL_GetGPUSwapchainTextureFormat(device, window)}, " +
            $"vsync {SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPUPresentMode.SDL_GPU_PRESENTMODE_VSYNC)}, " +
            $"mailbox {SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPUPresentMode.SDL_GPU_PRESENTMODE_MAILBOX)}");

        var tone = OpenTone();

        var pads = new List<IntPtr>();
        float stickX = 0, stickY = 0, triggers = 0;
        int held = -1;
        long frames = 0, framesThisSecond = 0;
        double nextReport = 1.0, worstMs = 0, lastFrame = clock.Elapsed.TotalSeconds;
        bool firstFrame = true;

        while (true)
        {
            SDL_Event e;
            while (SDL_PollEvent(&e))
            {
                switch ((SDL_EventType)e.type)
                {
                    case SDL_EventType.SDL_EVENT_GAMEPAD_ADDED:
                        var pad = SDL_OpenGamepad(e.gdevice.which);
                        Log(pad != null ? $"gamepad added: {SDL_GetGamepadName(pad)}" : $"gamepad added but SDL_OpenGamepad failed: {Error()}");
                        if (pad != null)
                        {
                            pads.Add((IntPtr)pad);
                        }
                        break;
                    case SDL_EventType.SDL_EVENT_GAMEPAD_REMOVED:
                        Log("gamepad removed");
                        break;
                    case SDL_EventType.SDL_EVENT_GAMEPAD_BUTTON_DOWN:
                        var button = (SDL_GamepadButton)e.gbutton.button;
                        Log($"button down: {button}");
                        held = (int)button;
                        if (button == SDL_GamepadButton.SDL_GAMEPAD_BUTTON_SOUTH && tone.stream != null)
                        {
                            tone.playing = true;
                        }
                        break;
                    case SDL_EventType.SDL_EVENT_GAMEPAD_BUTTON_UP:
                        if ((int)e.gbutton.button == held)
                        {
                            held = -1;
                        }
                        if ((SDL_GamepadButton)e.gbutton.button == SDL_GamepadButton.SDL_GAMEPAD_BUTTON_SOUTH)
                        {
                            tone.playing = false;
                        }
                        break;
                    case SDL_EventType.SDL_EVENT_GAMEPAD_AXIS_MOTION:
                        float value = e.gaxis.value / 32767f;
                        switch ((SDL_GamepadAxis)e.gaxis.axis)
                        {
                            case SDL_GamepadAxis.SDL_GAMEPAD_AXIS_LEFTX: stickX = value; break;
                            case SDL_GamepadAxis.SDL_GAMEPAD_AXIS_LEFTY: stickY = value; break;
                            case SDL_GamepadAxis.SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: triggers = Math.Max(0, value); break;
                        }
                        break;
                }
            }

            double now = clock.Elapsed.TotalSeconds;
            var colour = held switch
            {
                (int)SDL_GamepadButton.SDL_GAMEPAD_BUTTON_SOUTH => new SDL_FColor { r = 0.1f, g = 0.8f, b = 0.2f, a = 1 },
                (int)SDL_GamepadButton.SDL_GAMEPAD_BUTTON_EAST => new SDL_FColor { r = 0.9f, g = 0.1f, b = 0.1f, a = 1 },
                (int)SDL_GamepadButton.SDL_GAMEPAD_BUTTON_WEST => new SDL_FColor { r = 0.1f, g = 0.3f, b = 0.9f, a = 1 },
                (int)SDL_GamepadButton.SDL_GAMEPAD_BUTTON_NORTH => new SDL_FColor { r = 0.9f, g = 0.8f, b = 0.1f, a = 1 },
                _ => new SDL_FColor
                {
                    r = Math.Clamp(0.25f + 0.2f * (float)Math.Sin(now) + 0.4f * stickX, 0, 1),
                    g = Math.Clamp(0.25f + 0.2f * (float)Math.Sin(now * 1.3 + 2) - 0.4f * stickY, 0, 1),
                    b = Math.Clamp(0.35f + 0.2f * (float)Math.Sin(now * 0.7 + 4) + 0.5f * triggers, 0, 1),
                    a = 1,
                },
            };

            var commands = SDL_AcquireGPUCommandBuffer(device);
            if (commands == null)
            {
                Log($"FAIL SDL_AcquireGPUCommandBuffer: {Error()}");
                return;
            }
            SDL_GPUTexture* swapchain = null;
            uint sw = 0, sh = 0;
            if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, window, &swapchain, &sw, &sh))
            {
                Log($"FAIL SDL_WaitAndAcquireGPUSwapchainTexture: {Error()}");
                SDL_SubmitGPUCommandBuffer(commands);
                return;
            }
            if (swapchain != null)
            {
                var target = new SDL_GPUColorTargetInfo
                {
                    texture = swapchain,
                    clear_color = colour,
                    load_op = SDL_GPULoadOp.SDL_GPU_LOADOP_CLEAR,
                    store_op = SDL_GPUStoreOp.SDL_GPU_STOREOP_STORE,
                };
                var pass = SDL_BeginGPURenderPass(commands, &target, 1, null);
                SDL_EndGPURenderPass(pass);
                if (firstFrame)
                {
                    Log($"first frame: swapchain {sw}x{sh}");
                    firstFrame = false;
                }
            }
            if (!SDL_SubmitGPUCommandBuffer(commands))
            {
                Log($"FAIL SDL_SubmitGPUCommandBuffer: {Error()}");
                return;
            }

            if (tone.stream != null)
            {
                FeedTone(ref tone);
            }

            frames++;
            framesThisSecond++;
            double frameMs = (now - lastFrame) * 1000;
            lastFrame = now;
            worstMs = Math.Max(worstMs, frameMs);
            if (now >= nextReport)
            {
                Log($"fps {framesThisSecond} (worst frame {worstMs:F1} ms, {frames} frames, gc gen0 {GC.CollectionCount(0)}, pads {pads.Count})");
                framesThisSecond = 0;
                worstMs = 0;
                nextReport = now + 1.0;
            }
        }
    }

    struct Tone
    {
        public SDL_AudioStream* stream;
        public bool playing;
        public double phase;
    }

    const int Rate = 48000;

    static Tone OpenTone()
    {
        if (!SDL_InitSubSystem(SDL_InitFlags.SDL_INIT_AUDIO))
        {
            Log($"audio: SDL_InitSubSystem failed: {Error()}");
            return default;
        }
        var spec = new SDL_AudioSpec { format = SDL_AudioFormat.SDL_AUDIO_F32LE, channels = 2, freq = Rate };
        var stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, null, IntPtr.Zero);
        if (stream == null)
        {
            Log($"audio: SDL_OpenAudioDeviceStream failed: {Error()}");
            return default;
        }
        SDL_ResumeAudioStreamDevice(stream);
        Log("audio: OK (48 kHz stereo float; hold Cross for a tone)");
        return new Tone { stream = stream };
    }

    // Keeps about 50 ms queued: a 440 Hz tone while Cross is held, silence otherwise.
    static void FeedTone(ref Tone tone)
    {
        const int target = Rate / 20 * 2 * sizeof(float);
        int queued = SDL_GetAudioStreamQueued(tone.stream);
        if (queued >= target)
        {
            return;
        }
        int frames = (target - queued) / (2 * sizeof(float));
        var samples = new float[frames * 2];
        for (int i = 0; i < frames; i++)
        {
            float s = tone.playing ? 0.15f * (float)Math.Sin(tone.phase) : 0;
            tone.phase += 2 * Math.PI * 440 / Rate;
            samples[2 * i] = s;
            samples[2 * i + 1] = s;
        }
        fixed (float* data = samples)
        {
            SDL_PutAudioStreamData(tone.stream, (IntPtr)data, samples.Length * sizeof(float));
        }
    }
}
