#include <iostream>
#include "circuit.hpp"
#include "fault_sim.hpp"

using namespace fatag;

class FaultSimulator
{

private:
    Circuit circuit;
    FaultList fault_list;
    bool fault_dropping;

public:
    FaultSimulator(Circuit c, FaultList f, bool d) : circuit(c), fault_list(f), fault_dropping(d) {}

    void simulate_faults(std::vector<Pattern> pattern, simulationType type, FaultList list)
    {
        switch (type)
        {
        case SERIAL_FAULT:
            serial_fault_sim(pattern, list);
            break;
        case PARALLEL_FAULT:
            parallel_fault_sim(pattern, list);
            break;
        case PARALLEL_PATTERN:
            parallel_pattern_sim(pattern, list);
            break;
        default:
            std::cout << "FATAL: Fault Simulation Type Error";
            break;
        }
    }

    void serial_fault_sim(std::vector<Pattern> patterns, FaultList fault_list)
    {
        std::vector<std::string> detected_faults;
        for (auto pattern : patterns)
        {
            std::vector<bool> good_output = run_sim(circuit, pattern);
            for (auto fault : fault_list.faults)
            {
                Circuit faulty_circuit = inject_fault(circuit, fault);
                std::vector<bool> faulty_output = run_sim(faulty_circuit, pattern);
                bool detected = compare_output(good_output, faulty_output);

                if (detected)
                {
                    detected_faults.push_back(fault);
                    if (fault_dropping)
                        break;
                }
            }
        }
    }

    void parallel_fault_sim(std::vector<Pattern> patterns, FaultList fault_list);

    void parallel_pattern_sim(std::vector<Pattern> patterns, FaultList fault_list);

    bool compare_output(std::vector<bool> good_output, std::vector<bool> faulty_output);

    Circuit inject_fault(Circuit circuit, std::string fault);
};