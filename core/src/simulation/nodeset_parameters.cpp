#include <string>
#include <vector>

#include "core/util.h"
#include "netlist/netlist.h"
#include "nodeset_parameters.h"

NodesetEntry::NodesetEntry(std::string a_node, std::string a_voltage) :
    node(std::move(a_node)), voltage(std::move(a_voltage)) {}

bool NodesetEntry::operator==(const NodesetEntry& other) const {
    // compare all fields for equality
    return node == other.node && voltage == other.voltage;
}

NodesetParameters::NodesetParameters(std::vector<NodesetEntry> entries) :
    m_entries(std::move(entries)) {}

NodesetParameters NodesetParameters::from_xyce_directives(const std::vector<std::string>& directives) {
    // init the output entry list
    std::vector<NodesetEntry> entries;

    // scan every directive string for .NODESET
    for (const auto& directive : directives) {
        // tokenize the directive
        const auto tokens = tokenize(directive);

        // skip empty directives
        if (tokens.empty()) {
            continue;
        }

        // normalize the command token
        const std::string cmd = to_upper(tokens[0]);

        // handle only .NODESET
        if (cmd != ".NODESET") {
            continue;
        }

        // process pairs
        for (size_t i = 1; i < tokens.size(); ++i) {
            const auto& pair = tokens[i];
            // check if pair valid
            if (pair.find('=') != std::string::npos) {
                // split node and voltage
                const auto eq_pos = pair.find('=');
                const auto node_part = pair.substr(0, eq_pos);
                const auto voltage = pair.substr(eq_pos + 1);
                // validate and extract the node
                std::string node;
                if (node_part.substr(0, 2) == "V(" && node_part.back() == ')') {
                    // V(node)=voltage form
                    node = node_part.substr(2, node_part.length() - 3);
                }
                else if (node_part.size() >= 1 && (node_part[0] == 'V' || node_part[0] == 'v')) {
                    // bare voltage node name form (e.g. V1=5)
                    node = node_part;
                }
                else {
                    // invalid node format
                    continue;
                }
                // append entry
                entries.emplace_back(std::string(node), std::string(voltage));
            }
            else if (i + 1 < tokens.size()) {
                // node value pair form (e.g. .NODESET 2 3.1)
                entries.emplace_back(std::string(pair), std::string(tokens[i + 1]));
                ++i;
            }
        }
    }

    return NodesetParameters(std::move(entries));
}

std::vector<std::string> NodesetParameters::to_xyce_directives(const NetlistTopology& topology) const {
    // topology reserved for future wildcard expansion; pass-through for now
    (void)topology;

    // init the output directive list
    std::vector<std::string> directives;
    directives.reserve(m_entries.size());

    // emit one directive per entry
    for (const auto& entry : m_entries) {
        // format the node, wrapping in V(...) unless it is already a voltage node name
        std::string node = entry.node;
        if (node.empty() || (node[0] != 'V' && node[0] != 'v')) {
            node = "V(" + entry.node + ")";
        }
        // append one directive per entry
        directives.push_back(".NODESET " + node + "=" + entry.voltage);
    }

    // return directives
    return directives;
}

bool NodesetParameters::operator==(const NodesetParameters& other) const {
    // compare all entries for equality
    return m_entries == other.m_entries;
}
