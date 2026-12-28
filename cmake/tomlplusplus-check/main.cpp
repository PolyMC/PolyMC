#include <string_view>
#include <toml++/toml.h>

int main()
{
    toml::parse_result result = toml::parse(std::string_view{"a = 1"});
    return result ? 0 : 1;
}
