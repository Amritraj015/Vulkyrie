// Only apps and tests may import this module, because engine libraries don't link `Vulkyrie::Engine`. It must list
// every public module under engine/audio/.
export module vulkyrie.audio;

export import vulkyrie.audio.audio_clip;
export import vulkyrie.audio.audio_source;
export import vulkyrie.audio.audio_system;
