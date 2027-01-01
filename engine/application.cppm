// Only apps and tests may import this module, because engine libraries don't link `Vulkyrie::Engine`. It must list
// every public module under engine/application/.
export module vulkyrie.application;

export import vulkyrie.application.application;
export import vulkyrie.application.command_line_args;
