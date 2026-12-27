// Compiled twice: as it is, which has to work, and with LEAKING_MOVE defined,
// which must not compile (see CMakeLists.txt).
//   A move only callable that takes the target of one that can be copied but not
// moved uses the copy of that one as its move. The original is then not destroyed,
// which is only right for targets that need no destroying.

#include <psi/functionoid/functionoid.hpp>

namespace {

using psi::functionoid::callable;
using psi::functionoid::default_traits;
using psi::functionoid::support_level;

struct common_traits : default_traits
{
#ifndef LEAKING_MOVE
    static constexpr auto destructor = support_level::trivial;
#endif
};
struct copy_only_traits : common_traits
{
    static constexpr auto copyable = support_level::nofail;
    static constexpr auto moveable = support_level::na;
};
struct move_only_traits : common_traits
{
    static constexpr auto copyable = support_level::na;
    static constexpr auto moveable = support_level::nofail;
};

} // namespace

int main()
{
    int const value{ 1 };
    callable<int(), copy_only_traits> const source{ [ &value ]{ return value; } };
    callable<int(), move_only_traits> const taken { source };
    return taken() + source() == 2 ? 0 : 1;
}
