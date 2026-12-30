#include "Commands.hpp"

#include <algorithm>
#include <iostream>

int main(int argc, char** argv) {
    std::vector<std::string> args(argv + 1, argv + argc);
    if (!args.empty() && args[0] == "mcp") {
        if (args.size() == 1) return tools::serve(std::filesystem::current_path());
        if (args.size() == 3 && args[1] == "--project") return tools::serve(std::filesystem::absolute(args[2]));
        std::cerr << "Use vke mcp [--project DIR]\n";
        return 2;
    }
    const auto result = tools::invoke(args, std::filesystem::current_path());
    const bool structured = std::find(args.begin(), args.end(), "--json") != args.end();
    auto text = structured ? result.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) : tools::plain(result);
    std::cout << text;
    if (text.empty() || text.back() != '\n') std::cout << '\n';
    return result.at("exit").get<int>();
}
