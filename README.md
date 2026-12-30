<img src="logo.png" width="120" alt="Karaoke logo">

# Karaoke

A [Geode](https://geode-sdk.org) mod for Geometry Dash. Sing the lyrics while you play. They show up at the top of the screen, and if you get too many lines wrong, **you die**.

## Making karaoke for a level

Press the **microphone** on the page of a level:

| Color | Meaning |
|---|---|
| Blue | The song was not scanned yet. Press it to look for lyrics |
| Pink | It is being scanned. Press it to see how far it is |
| Green | Karaoke is on |
| Gray | Karaoke is off, or the song has no English lyrics |

Before the first scan, the mod asks to download a speech model (547 MB). Scanning takes a few seconds with a good graphics card, and about as long as the song without one. The first scan is slower. A song only has to be scanned once, and then works for every level that uses it.

If you allow it, the mod also looks for the song on [LRCLIB](https://lrclib.net), a free lyrics database, and compares those lyrics with what it heard. If they fit, they are used to correct mistakes.

If the lyrics are not online, there can be mistakes in them. Then the game is less strict: missing a couple of words is fine as long as you sing along.

## Dying

You have **3 strikes** in every attempt. The third wrong line kills you. In the settings you can change how many you get, or turn on Never Die to try a song first.

## Singing

- Use headphones, so your microphone only hears you.
- Only English can be checked.

## Privacy

The mod asks before each of these happens for the first time:

- **Microphone**: it is only on while you play a karaoke level. What you sing is only listened to on your own computer, and never saved or sent anywhere. Turn off Use Microphone in the settings to take the permission back.
- **Looking up lyrics**: the name and artist of a song are sent to LRCLIB when you scan it. You can change your answer with Look Up Lyrics Online in the settings.
- **Downloading the speech model**: it comes from [Hugging Face](https://huggingface.co/ggerganov/whisper.cpp). Songs are then scanned on your own computer.

## Settings

| Setting | What it does |
|---|---|
| Difficulty | How much of each line you have to get right, and how far off your timing can be |
| Never Die | Singing wrong only costs you points |
| Strikes | How many wrong lines it takes to kill you, from 1 to 25. The default is 3 |
| Use Microphone | Karaoke only works while this is on. Off until you allow it |
| Microphone Name | Which microphone to use. Empty means the Windows default |
| Audio Delay | Makes up for the delay of your headphones and microphone |
| Look Up Lyrics Online | Corrects the lyrics with LRCLIB. Without it, you get more leeway when singing. Off until you allow it |
| Scan with Graphics Card | Makes scanning much faster. Turn it off if the game crashes during a scan |
| Lyrics Size, Show Score | How the lyrics and your score are shown |

## Install

You need Windows with its English speech recognition, Geometry Dash 2.2091, Geode 6.2.0 or newer, the mod [Node IDs](https://geode-sdk.org/mods/geode.node-ids) 1.25.1 or newer and a microphone. Scanning songs also needs a processor with AVX2, which most since 2013 have.

1. If you don't have Node IDs yet, get it from Geode's mod list in the game.
2. Download the `.geode` file of this mod from [Releases](../../releases).
3. Put it in the `geode/mods` folder inside your Geometry Dash folder.
4. Restart the game.

## Code

[HOW_IT_WORKS.md](HOW_IT_WORKS.md) explains every file and every hook. The programs in `test` check the judging, the lyrics and the scanner outside of the game.

## Made with AI
The code was written by AI (Claude by Anthropic), based on the ideas and feedback of KSol72. The mod also uses OpenAI's Whisper speech recognition model to find the lyrics in a song.

## Credits

- [whisper.cpp](https://github.com/ggml-org/whisper.cpp) and the Whisper model by OpenAI, both under the MIT License. The full license text is in [about.md](about.md).
- [Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) by Khronos, under the Apache License 2.0.
- [LRCLIB](https://lrclib.net) for the online lyrics.

## Contact

Found a bug? Open an [issue](../../issues) or message **KSol** on Discord.
