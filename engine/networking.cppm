// Apps and tests only: engine libraries don't link `Vulkyrie::Engine`.
// Every public module under engine/networking/ is listed here.
export module vulkyrie.networking;

export import vulkyrie.networking.client;
export import vulkyrie.networking.server;
