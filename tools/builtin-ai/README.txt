SAGE - BUILT-IN AI (optional download)
======================================
A free AI that runs on your own PC, offline, for Sage. No account, no key, nothing else to install.

1. Install this archive with your mod manager, like the main Sage file (Sage itself is required).
2. In game: SKSE Menu Framework > Sage > Settings > AI > "Built-in AI (free, offline, optional download)".
3. Ask Sage something. The first answer takes longer while the model loads (up to a minute or two).

Settings > AI:
- Use graphics card: faster, but uses about 3-5 GB of video memory next to the game. Turn it off if the game
  stutters or Sage says the AI ran out of memory; the AI then runs on the processor (slower).
- Start now / Stop: load the model before your first question, or free the memory.

The AI stops automatically when you quit the game or pick another AI.
This is a small model: good for quick game questions, less clever than Claude or ChatGPT.

Contents: llama.cpp server (MIT, see LICENSE-llama.cpp.txt) and the Qwen3.5-4B model
(Apache 2.0, see NOTICE-Qwen.txt and LICENSE-Qwen-Apache-2.0.txt).
