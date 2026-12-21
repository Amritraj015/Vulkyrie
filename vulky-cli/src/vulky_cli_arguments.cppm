module;

#include <string>

export module vulky.vulky_cli_arguments;

export namespace VCLI {
    struct VulkyCliArguments {
    public:
        bool showHelp = false;
        bool showVersion = false;
        bool verboseLogging = false;
        std::string configFilePath = "N/A";
    };
} // namespace VCLI
