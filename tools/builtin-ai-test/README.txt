Built-in AI tool-call test (developer tool, not shipped).

Starts llama-server the way Sage does and sends each request in cases\ N times,
then writes every reply and a summary.json to results\.

  powershell -ExecutionPolicy Bypass -File run-test.ps1 -BuiltinDir "<Skyrim>\Data\SKSE\Plugins\Sage\BuiltinAI"

Each case is a full /v1/chat/completions body built from Sage's small-model prompt
and tool list. A good run calls the expected tool instead of answering in prose.
