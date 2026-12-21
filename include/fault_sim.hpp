#include <cstdint>

namespace fatag
{
    enum simulationType
    {
        SERIAL_FAULT,
        PARALLEL_FAULT,
        PARALLEL_PATTERN
    };

    enum collapseType
    {
        NONE,
        EQUIVALENCE,
        DOMINANCE
    };

    struct FaultList
    {
        int num; // Number of faults in list
        bool is_collapsed;
        collapseType type; // NONE if not collapsed
        std::vector<std::string> faults;
    };

    struct Pattern
    {
        int length; // Number of inputs
        std::uint64_t value;
    };

    struct PatternList
    {
        std::vector<Pattern> patterns;
    };

} // namespace fatag