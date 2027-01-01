// Only apps and tests may import this module, because engine libraries don't link `Vulkyrie::Engine`. It must list
// every public module under engine/networking/.
export module vulkyrie.networking;

export import vulkyrie.networking.client;
export import vulkyrie.networking.server;
