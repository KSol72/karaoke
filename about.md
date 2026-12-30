# Karaoke

Sing the lyrics while you play. They show up at the top of the screen, and if you get too many lines wrong, **you die**.

## Making karaoke for a level

Press the **microphone** on the page of a level:

- **Blue**: the song was not scanned yet. Press it to look for lyrics.
- **Pink**: it is being scanned. Press it to see how far it is.
- **Green**: karaoke is on.
- **Gray**: karaoke is off, or the song has no English lyrics.

Before the first scan, the mod asks to download a speech model (547 MB). Scanning happens on your own computer. It takes a few seconds with a good graphics card, and about as long as the song without one. The first scan is slower. A song only has to be scanned once, and then works for every level that uses it.

If you allow it, the mod also looks for the song on [LRCLIB](https://lrclib.net), a free lyrics database, and compares those lyrics with what it heard. If they fit, they are used to correct mistakes. Only the name and artist of the song are sent there.

If the lyrics are not online, there can be mistakes in them. Then the game is **less strict**: missing a couple of words is fine as long as you sing along.

## Dying

You have **3 strikes** in every attempt. The third wrong line kills you. In the settings you can change how many you get, or turn on **Never Die**.

## Singing

- Use **headphones**, so your microphone only hears you.
- Only **English** can be checked, with the speech recognition of Windows.

## Privacy

- The mod **asks first** before it uses your microphone, looks up a song online or downloads the speech model. You can change the first two in the settings.
- The microphone is only on while you play a karaoke level. What you sing is never saved or sent anywhere.

## AI Disclaimer

The code of this mod was made with AI (Claude by Anthropic), based on the ideas and feedback of KSol72. It also uses the Whisper speech recognition model by OpenAI to find the lyrics in a song.

## Credits

Running it on graphics cards uses the [Vulkan headers](https://github.com/KhronosGroup/Vulkan-Headers) by Khronos, under the Apache License 2.0.

Finding the lyrics is done with [whisper.cpp](https://github.com/ggml-org/whisper.cpp) and the Whisper model by OpenAI, both under the MIT License:

```
MIT License

Copyright (c) 2023-2026 The ggml authors

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```
