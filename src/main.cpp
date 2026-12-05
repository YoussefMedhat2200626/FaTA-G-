#include "cli.hpp"
#include "parser.hpp"

#include <iostream>

int main(int argc, char** argv) {
    auto cli = fatag::parse_cli(argc, argv);
    if (!cli.ok) {
        std::cerr << "ERROR CLI line 0: " << cli.error_message << "\n";
        return 1;
    }

    auto parsed = fatag::parse_bench_file(cli.options.netlist_path);
    if (!parsed.ok) {
        std::cerr << parsed.error.format() << "\n";
        return parsed.error.exit_code;
    }

    const auto& ckt = parsed.circuit;
    std::cout << "Parsed " << ckt.name
              << " | PIs=" << ckt.pi_nets.size()
              << " POs=" << ckt.po_nets.size()
              << " Gates=" << ckt.gates.size()
              << " Nets=" << ckt.nets.size()
              << " Lines=" << ckt.num_lines
              << " MaxLevel=" << ckt.max_level << "\n";
    return 0;
}
