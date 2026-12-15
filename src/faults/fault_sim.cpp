#include <iostream>
#include "circuit.hpp"
#include "fault_sim.hpp"

using namespace fatag;

class FaultSimulator
{

private:
    Circuit circuit;
    FaultList fault_list;

public:
    FaultSimulator(Circuit c, FaultList f) : circuit(c), fault_list(f) {}

    void simulate_faults(std::vector<Pattern> pattern, simulationType type)
    {
        switch (type)
        {
        case SERIAL_FAULT:
            serial_fault_sim(pattern);
            break;
        case PARALLEL_FAULT:
            parallel_fault_sim(pattern);
            break;
        case PARALLEL_PATTERN:
            parallel_pattern_sim(pattern);
            break;
        default:
            std::cout << "FATAL: Fault Simulation Type Error";
            break;
        }
    }

    void serial_fault_sim(std::vector<Pattern> pattern);

    void parallel_fault_sim(std::vector<Pattern> pattern);

    void parallel_pattern_sim(std::vector<Pattern> pattern);
};