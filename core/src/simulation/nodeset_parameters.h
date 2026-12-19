#pragma once

#include <string>
#include <vector>

struct NetlistTopology;

// entry for a nodeset directive
struct NodesetEntry
{
    // construct a nodeset entry from node and voltage
    NodesetEntry(std::string node, std::string voltage);

    // node name
    std::string node;
    // voltage value
    std::string voltage;

    // equality operator
    [[nodiscard]] bool operator==(const NodesetEntry& other) const;
};

// nodeset parameters class — parses and serializes Xyce .NODESET directives independent of the analysis type
class NodesetParameters
{
public:
    // construct an empty nodeset parameters instance
    NodesetParameters() = default;

    // construct a nodeset parameters instance from individual entries
    explicit NodesetParameters(std::vector<NodesetEntry> entries);

    // parse all .NODESET directives into a NodesetParameters instance
    [[nodiscard]] static NodesetParameters from_xyce_directives(const std::vector<std::string>& directives);

    // serialize this instance to a list of Xyce directive strings
    [[nodiscard]] std::vector<std::string> to_xyce_directives(const NetlistTopology& topology) const;

    // check whether this instance holds any entries
    [[nodiscard]] bool empty() const { return m_entries.empty(); }

    // access the underlying entries (read-only)
    [[nodiscard]] const std::vector<NodesetEntry>& entries() const { return m_entries; }

    // equality operator
    [[nodiscard]] bool operator==(const NodesetParameters& other) const;

private:
    // interior list of nodeset entries
    std::vector<NodesetEntry> m_entries;
};
