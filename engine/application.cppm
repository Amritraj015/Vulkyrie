// Apps and tests only: engine libraries don't link `Vulkyrie::Engine`.
// Every public module under engine/application/ is listed here except `device_creation_info`, which only tests import.
export module vulkyrie.application;

export import vulkyrie.application.application;
