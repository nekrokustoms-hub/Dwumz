# Abyss Kit: build and install (no coding tools needed)

1. Make a free account at github.com and create a new repository.
2. Unzip this project. On the repository page choose "uploading an existing file" and drag in
   CMakeLists.txt and the Source folder. Commit.
3. Choose Add file > Create new file. Name it exactly `.github/workflows/build.yml`,
   paste in everything from build-workflow.txt, and commit.
4. Open the Actions tab. Wait for the build to finish (green tick).
5. Click the finished run and download the file for your system under Artifacts.

## Install
- Windows: copy the `Abyss Kit.vst3` folder to `C:\Program Files\Common Files\VST3`
- Mac: unzip, copy to `/Library/Audio/Plug-Ins/VST3`, then in Terminal run:
  `sudo xattr -cr "/Library/Audio/Plug-Ins/VST3/Abyss Kit.vst3"`
Then rescan plugins in your DAW.

## Play
MIDI notes: Kick 36, Snare 38, Closed hat 42, Open hat 46, Rack tom 48, Floor tom 43,
China 52, Crash 49, Sub drop 33.

## Your samples
Load or drag files onto a pad column. Synth and Sample knobs set the blend:
Synth at 0 replaces the synth sound, both up runs them in parallel.
Add _v1, _v2, _v3 to filenames for soft, medium, hard. Multiple files per level rotate.
Keep the files where they are: the project stores their locations, not the audio.

If a build fails (red cross), open it, copy the error text and send it to Claude.
JUCE has its own license terms; read them before selling or sharing the plugin.
