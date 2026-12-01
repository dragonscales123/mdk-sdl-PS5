namespace Mdk.Engine.Platform;

/// <summary>The PlayStation 5 build (-p:MdkPs5=true, the MDK_PS5 constant; ps5-work mdk/build.sh).
/// A homebrew title: the game files and the user folder (settings, saves, mods, mdk.log) are the
/// title's folder, /app0; one fullscreen display on Vulkan; a gamepad; no HTTP, no HD texture
/// maker. Where the game asks what it can offer, the console answers as Android does (a phone has
/// the same limits), while touch controls and the mobile look stay off.</summary>
public static class Ps5
{
#if MDK_PS5
    public const bool Active = true;
#else
    public const bool Active = false;
#endif

    /// <summary>The title's folder: eboot.bin, the game's TRAVERSE, FALL3D, STREAM and MISC.</summary>
    public const string Folder = "/app0";
}
