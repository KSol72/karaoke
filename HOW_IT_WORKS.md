# How Karaoke works

This explains the code for someone who is new to C++. The code itself was written by an AI (Claude).

## The idea in one paragraph

Karaoke needs to know three things: which words are in a song, when each of them is sung, and whether you are singing them. The first two come from a **chart**, a small file with every word and its time. Some charts come with the mod, and the others are made by **scanning** a song once with a speech model. The third is done while you play, by the speech recognition of Windows. If too many lines are wrong, the mod kills your player like a spike would.

## Words you need

- **Hook**: Geode lets a mod put its own function in front of one of the game's. Ours always call the original too.
- **Thread**: a part of a program that runs at the same time as the rest. Without them, the game would freeze during a scan.
- **Main thread**: the one that runs the game. Only this one may touch buttons, labels and levels.
- **Mutex**: a lock, so that two threads don't use the same value at the same time.
- **Model**: the big file with everything an AI has learned. This one is OpenAI's Whisper, which turns sound into text.
- **SAPI**: the speech recognition that has been in Windows for many years. It is worse than Whisper, but fast enough to listen live.

## The files

| File | What it does |
|---|---|
| `src/main.cpp` | The hooks, the buttons and all questions to the player |
| `src/LyricHud.cpp` | The lyrics, strikes and results on the screen |
| `src/ScanPopup.cpp` | The window with the progress of a scan |
| `src/SongScan.cpp` | One scan from start to end: download the model, read the song, listen, look up the lyrics, save |
| `src/Charts.cpp` | Reads and saves charts, and remembers for which levels karaoke is on |
| `src/Download.cpp` | Downloads one piece of the model |
| `src/Online.cpp` | Asks LRCLIB for lyrics |
| `src/Background.cpp` | Runs slow work in the background, and waits for it when the game closes |
| `src/core/Session.cpp` | Connects the microphone, the recognition and the judge while you play |
| `src/core/MicCapture.cpp` | Records the microphone |
| `src/core/SpeechEngine.cpp` | Gives the sound to SAPI, and gets words with times back |
| `src/core/Judge.cpp` | Decides if a line was sung well enough |
| `src/core/SoundKey.cpp` | Decides if two words sound the same |
| `src/core/LyricScanner.cpp` | Runs Whisper on a song, and throws away what it made up |
| `src/core/LyricMatch.cpp` | Finds the right lyrics from LRCLIB, and corrects the scan with them |
| `src/core/Thread.hpp` | A thread that can't throw an exception |
| `charts/` | The charts that come with the mod |
| `test/` | Programs that test all of this without the game |
| `tools/make_chart.py` | Was used to make the charts that come with the mod |

Nothing in `src/core` knows about Geometry Dash. That is why it can be tested outside of the game.

## Every hook

| Hook | Why it is needed |
|---|---|
| `PlayLayer::init` | A level starts. If karaoke is on, load the chart, add the lyrics to the screen and turn on the microphone |
| `PlayLayer::postUpdate` | Runs every frame. Tells the judge where the song is, and kills the player after the last strike |
| `PlayLayer::levelComplete` | Shows the results and turns off the microphone |
| `PlayLayer::onQuit` | Turns off the microphone when you leave, and lets a waiting scan go on |
| `LevelInfoLayer::init` | Adds the microphone button to the page of a level |
| `CreatorLayer::init` | Adds the button that lists all karaoke levels |

None of them needs a certain order with other mods, so none asks for a priority.

Both buttons go into menus from **Node IDs**, a mod that gives the parts of the game's menus names. All mods share these menus, and they make room for every button by themselves. That is why Node IDs has to be installed.

The mod only makes levels harder. It can't give an advantage, so it has nothing to report as a cheat.

## What the player is asked

Nothing in this list happens before the player said yes once.

| What | Where in the code | Where to take it back |
|---|---|---|
| Use the microphone | `askForMicrophone` in `main.cpp` | Use Microphone in the settings. This also works in the middle of a level |
| Send the name and artist of a song to LRCLIB | `askAboutLookup` in `main.cpp` | Look Up Lyrics Online in the settings |
| Download 547 MB from Hugging Face | `askForModel` in `main.cpp` | It is only downloaded once. Stop cancels it |

Both settings are off for new players. `isEnabled` in `Charts.cpp` is false without the permission for the microphone, and it is the only way a session starts.

## How a song is scanned

1. **Read the song** with the game's own FMOD, so that the times fit to the game.
2. **Listen twice** with Whisper, in pieces of 28 seconds. The second time the pieces start somewhere else.
3. **Throw away what was made up.** Where nobody sings, Whisper invents text. Real words are heard again the second time, invented ones usually change. Whole invented sentences also give themselves away, because all of their words are at the same moment (`withoutMadeUp`).
4. **Compare with LRCLIB**, if allowed. Lyrics only count if at least half of the words that were heard are in them. They are then used to correct words, not to replace the times.
5. **Save** the chart in the `songs` folder of the mod's save folder.

## How words are compared

"Their" and "there" sound the same, so singing one has to count as the other. `soundKey` turns a word into how it sounds. It is based on **Metaphone**, a well known method from 1990 by Lawrence Philips, with two changes: vowels are kept in a simple form, and voiced consonants stay apart, because otherwise "me" and "my" or "love" and "life" would be the same word.

Spelling rules can't cover everything, so there is a short list of irregular words like "one" and "eye".

`soundsSimilar` allows small mistakes. It counts how many sounds have to be changed to get from one word to the other (the **Levenshtein distance**), and allows a third of them.

## Threads

| Thread | What it does | How it ends |
|---|---|---|
| Microphone, recognition | While a karaoke level is open | `Session::stop` tells them to stop, and waits for them |
| Scan, saving a download, comparing lyrics | Geode's own background threads, through `background::run` | They check `cancel`, and are counted |

They never touch the game. Results go back with `queueInMainThread`, and are thrown away if the scan was cancelled. When the game closes, `$on_game(Exiting)` in `main.cpp` stops everything and waits, for at most 5 seconds.

## The one place with exceptions

Exceptions are a risk in mods, so this code has none. But whisper.cpp throws them when a graphics driver fails, and there is no setting to turn that off. `guarded` in `LyricScanner.cpp` catches them right around each call that can do it. The scan then starts again on the processor.

If a driver crashes the whole game, nothing can catch that. So a small file says that a scan is using the graphics card. If it is still there after two crashes, the card is left alone.

## What could break it

- **A Geometry Dash update** that changes how songs are played or how a level starts.
- **A Windows without English speech recognition.** The mod then says so, and you can't die.
- **Another mod that changes the music** in a way that the game's own position in the song is wrong.
- **LRCLIB or Hugging Face going offline.** Songs that were scanned before still work. New ones work without LRCLIB, but need the model.
- **Another platform.** The microphone and the recognition only exist on Windows.

## Questions a reviewer could ask

**Is anything I sing recorded?**
No. The sound goes from `MicCapture` into a buffer in memory, SAPI reads it from there, and then it is gone. No file is written, and the only code that uses the internet is `Download.cpp` and `Online.cpp`.

**What exactly is sent to LRCLIB?**
The title and the artist of the song, and the name "Karaoke mod for Geometry Dash". Up to three searches per scan.

**Why not use Whisper while playing?**
It is too slow for that without a good graphics card, and it needs whole sentences. SAPI can be told which words to expect, which makes it good enough.

**How do you know the downloaded model is the right file?**
The link points to one exact version, and the SHA-256 checksum has to match. Otherwise the file is deleted.

**Why is there a list of words like "remix" and "official"?**
Song names in the game often have such additions, and LRCLIB doesn't. No rule could find them. If one is missing, a search finds less, but never something wrong, because the lyrics still have to fit to the song.

**Why does the player die through `destroyPlayer`?**
That is the game's own function for it, so practice mode, other mods and the death counter all work like with a normal death.

**Why is vulkan-1.dll loaded so late?**
It comes with the graphics driver, and not every PC has it. If it was needed right at the start, the whole mod wouldn't load there.

**Why are the precompiled headers off for two files?**
Visual C++ 14.44 crashes ("internal compiler error") when a file uses both Geode's precompiled header and its async tasks. That header only makes compiling faster.

**Why `/EHs`?**
With the usual setting, the compiler expects that C functions never throw exceptions. Whisper's do. A test showed that the program then closes instead of reaching the `catch`.

**What happens if the scan is wrong?**
Words that LRCLIB didn't confirm are judged less strictly, and missing a couple of them never counts.

## Running the tests

- `karaoke_test logic` checks the judge and the word comparison. `karaoke_test sing` plays a recorded voice in real time, as if someone was singing.
- `match_test logic` checks the lyrics with made up songs.
- `scan_test` scans real songs like the mod does. With `SCAN_BREAK=1` it pretends that the graphics driver fails.

Each file says at the top how to compile it.
