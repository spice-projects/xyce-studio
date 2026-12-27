#include "kicad_probe.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "common/commands/editor_commands.pb.h"
#include "common/types/base_types.pb.h"
#include "common/types/enums.pb.h"
#include "schematic/schematic_commands.pb.h"
#include "schematic/schematic_types.pb.h"

namespace
{
    // the offset between a selected item and its annotation in nanometres
    constexpr std::int64_t ANNOTATION_OFFSET_NM = 1270000;

    // the annotation font size in nanometres
    constexpr std::int64_t ANNOTATION_SIZE_NM = 800000;

    // convert a schematic net name into the name the KiCad SPICE exporter emits
    std::string spice_net_name(const std::string& raw) {
        // expand markup and remove backslash escapes
        std::string expanded;
        expanded.reserve(raw.size());
        // scan the raw net name
        for (std::size_t index = 0; index < raw.size(); ++index) {
            // copy an escaped character literally
            if (raw[index] == '\\' && index + 1 < raw.size()) {
                expanded.push_back(raw[++index]);
                continue;
            }
            // convert one markup wrapper when present
            if ((raw[index] == '~' || raw[index] == '_' || raw[index] == '^') && index + 1 < raw.size() && raw[index + 1] == '{') {
                // find the closing brace
                const std::size_t close = raw.find('}', index + 2);
                // treat an unterminated wrapper as literal text
                if (close == std::string::npos) {
                    expanded.push_back(raw[index]);
                    continue;
                }
                // keep the overbar marker while dropping sub/superscript wrappers
                if (raw[index] == '~')
                    expanded.push_back('~');
                // append the recursively converted content
                expanded += spice_net_name(raw.substr(index + 2, close - index - 2));
                // continue after the closing brace
                index = close;
                continue;
            }
            // keep an ordinary character
            expanded.push_back(raw[index]);
        }
        // replace characters the SPICE exporter rewrites
        for (char& character : expanded) {
            // map every disallowed character to an underscore
            if (character == '%' || character == '(' || character == ')' || character == ',' || character == '[' || character == ']' || character == '<' || character == '>' || character == '~' || character == ' ')
                character = '_';
        }
        // collapse local ground names like the SPICE exporter does
        const std::size_t slash = expanded.rfind('/');
        const std::string local = slash == std::string::npos ? expanded : expanded.substr(slash + 1);
        // compare the local name case-insensitively
        std::string local_lower = local;
        std::transform(local_lower.begin(), local_lower.end(), local_lower.begin(), [](const unsigned char character) { return static_cast<char>(std::tolower(character)); });
        // keep ground names local unless the name carries a literal trailing slash
        if ((local_lower == "0" || local_lower == "gnd") && !expanded.ends_with("//" + local))
            expanded = local;
        // avoid the double slash that SPICE treats as a comment
        std::size_t double_slash = expanded.find("//");
        // replace every leading slash pair with the root marker
        while (double_slash != std::string::npos) {
            // replace one occurrence
            expanded.replace(double_slash, 2, "/root/");
            // find the next occurrence after the replacement
            double_slash = expanded.find("//", double_slash + 6);
        }
        // hand out the SPICE-compatible name
        return expanded;
    }

    // check whether one property carries the requested key and value
    bool has_property(const kiapi::schematic::types::SchematicText& item, const std::string& key, const std::string& value) {
        // inspect every property
        for (const kiapi::common::types::CustomProperty& property : item.custom_properties()) {
            // return true when the pair matches
            if (property.key() == key && property.value() == value)
                return true;
        }
        // no matching property exists
        return false;
    }

    // replace the probe properties of one annotation while preserving foreign properties
    void write_properties(kiapi::schematic::types::SchematicText& item, const KiCadProbeAnnotation& annotation) {
        // keep every property this probe does not own
        std::vector<std::pair<std::string, std::string>> kept;
        // scan the existing properties
        for (const kiapi::common::types::CustomProperty& property : item.custom_properties()) {
            // drop the keys this probe owns
            if (property.key().rfind("xyce.", 0) == 0)
                continue;
            // keep the foreign property
            kept.emplace_back(property.key(), property.value());
        }
        // clear the old properties
        item.clear_custom_properties();
        // restore the foreign properties
        for (const std::pair<std::string, std::string>& property : kept) {
            // append one restored property
            kiapi::common::types::CustomProperty* restored = item.add_custom_properties();
            restored->set_key(property.first);
            restored->set_value(property.second);
        }
        // identify the annotation expression
        kiapi::common::types::CustomProperty* expression = item.add_custom_properties();
        expression->set_key("xyce.expression");
        expression->set_value(annotation.expression);
        // identify the measurement operation
        kiapi::common::types::CustomProperty* operation = item.add_custom_properties();
        operation->set_key("xyce.measure");
        operation->set_value(annotation.operation);
        // record the analysis the measurement came from
        kiapi::common::types::CustomProperty* analysis = item.add_custom_properties();
        analysis->set_key("xyce.analysis");
        analysis->set_value(annotation.analysis);
        // record the dataset revision the measurement came from
        kiapi::common::types::CustomProperty* revision = item.add_custom_properties();
        revision->set_key("xyce.revision");
        revision->set_value(std::to_string(annotation.revision));
    }

    // fill a new annotation item with its text and placement
    void fill_annotation(kiapi::schematic::types::SchematicText& item, const KiCadProbeTarget& target, const KiCadProbeAnnotation& annotation) {
        // set the visible text
        item.mutable_text()->set_text(annotation.text);
        // place the annotation beside the selected item
        kiapi::common::types::Vector2* position = item.mutable_text()->mutable_position();
        position->set_x_nm(target.anchor.x_nm() + ANNOTATION_OFFSET_NM);
        position->set_y_nm(target.anchor.y_nm() - ANNOTATION_OFFSET_NM);
        // size the annotation text like a normal schematic label
        kiapi::common::types::Vector2* size = item.mutable_text()->mutable_attributes()->mutable_size();
        size->set_x_nm(ANNOTATION_SIZE_NM);
        size->set_y_nm(ANNOTATION_SIZE_NM);
        // keep the annotation out of electrical simulations
        item.set_exclude_from_sim(true);
        // keep the annotation editable
        item.set_locked(kiapi::common::types::LS_UNLOCKED);
        // write the identifying properties
        write_properties(item, annotation);
    }
} // namespace

KiCadProbe::KiCadProbe(KiCadConnection& connection) :
    m_connection(connection) {}

std::optional<KiCadProbeTarget> KiCadProbe::resolve_target(std::string& error) {
    try {
        // query the open schematic documents
        kiapi::common::commands::GetOpenDocuments command;
        command.set_type(kiapi::common::types::DOCTYPE_SCHEMATIC);
        const auto documents = m_connection.request<kiapi::common::commands::GetOpenDocumentsResponse>(command);
        // reject a session without an open schematic
        if (documents.documents().empty()) {
            error = "KiCad did not report an open schematic document";
            return std::nullopt;
        }
        // build the target over the active document
        KiCadProbeTarget target;
        target.document = documents.documents().Get(0);
        target.project_path = target.document.project().path();
        // read the current schematic selection
        kiapi::common::types::ItemHeader header;
        *header.mutable_document() = target.document;
        kiapi::common::commands::GetSelection selection_command;
        *selection_command.mutable_header() = header;
        const auto selection = m_connection.request<kiapi::common::commands::SelectionResponse>(selection_command);
        // reject an empty selection
        if (selection.items().empty()) {
            error = "no schematic item is selected";
            return std::nullopt;
        }
        // inspect every selected item until one translates to an expression
        for (const google::protobuf::Any& any : selection.items()) {
            // inspect a wire or line item
            kiapi::schematic::types::SchematicLine line;
            if (any.UnpackTo(&line)) {
                // only an electrical wire names a node
                if (line.type() != kiapi::schematic::types::SLT_WIRE)
                    continue;
                // resolve the wire net name
                const std::optional<std::string> net = net_for_item(target.document, line.id().value(), error);
                // stop when the wire cannot resolve
                if (!net.has_value())
                    return std::nullopt;
                // build the target from the wire
                target.expression = "V(" + *net + ")";
                target.item_id = line.id().value();
                // place the annotation at the wire midpoint
                target.anchor.set_x_nm((line.start().x_nm() + line.end().x_nm()) / 2);
                target.anchor.set_y_nm((line.start().y_nm() + line.end().y_nm()) / 2);
                return target;
            }
            // inspect a local label
            kiapi::schematic::types::LocalLabel local_label;
            if (any.UnpackTo(&local_label)) {
                // resolve the label net name
                const std::optional<std::string> net = net_for_item(target.document, local_label.id().value(), error);
                // stop when the label cannot resolve
                if (!net.has_value())
                    return std::nullopt;
                // build the target from the label
                target.expression = "V(" + *net + ")";
                target.item_id = local_label.id().value();
                target.anchor = local_label.position();
                return target;
            }
            // inspect a global label
            kiapi::schematic::types::GlobalLabel global_label;
            if (any.UnpackTo(&global_label)) {
                // resolve the label net name
                const std::optional<std::string> net = net_for_item(target.document, global_label.id().value(), error);
                // stop when the label cannot resolve
                if (!net.has_value())
                    return std::nullopt;
                // build the target from the label
                target.expression = "V(" + *net + ")";
                target.item_id = global_label.id().value();
                target.anchor = global_label.position();
                return target;
            }
            // inspect a hierarchical label
            kiapi::schematic::types::HierarchicalLabel hierarchical_label;
            if (any.UnpackTo(&hierarchical_label)) {
                // resolve the label net name
                const std::optional<std::string> net = net_for_item(target.document, hierarchical_label.id().value(), error);
                // stop when the label cannot resolve
                if (!net.has_value())
                    return std::nullopt;
                // build the target from the label
                target.expression = "V(" + *net + ")";
                target.item_id = hierarchical_label.id().value();
                target.anchor = hierarchical_label.position();
                return target;
            }
            // inspect a directive label
            kiapi::schematic::types::DirectiveLabel directive_label;
            if (any.UnpackTo(&directive_label)) {
                // resolve the label net name
                const std::optional<std::string> net = net_for_item(target.document, directive_label.id().value(), error);
                // stop when the label cannot resolve
                if (!net.has_value())
                    return std::nullopt;
                // build the target from the label
                target.expression = "V(" + *net + ")";
                target.item_id = directive_label.id().value();
                target.anchor = directive_label.position();
                return target;
            }
            // inspect a junction
            kiapi::schematic::types::Junction junction;
            if (any.UnpackTo(&junction)) {
                // resolve the junction net name
                const std::optional<std::string> net = net_for_item(target.document, junction.id().value(), error);
                // stop when the junction cannot resolve
                if (!net.has_value())
                    return std::nullopt;
                // build the target from the junction
                target.expression = "V(" + *net + ")";
                target.item_id = junction.id().value();
                target.anchor = junction.position();
                return target;
            }
            // inspect a placed symbol
            kiapi::schematic::types::SchematicSymbolInstance symbol;
            if (any.UnpackTo(&symbol)) {
                // read the reference designator
                const std::string reference = symbol.has_reference_field() ? symbol.reference_field().text().text() : std::string{};
                // reject a symbol without a reference
                if (reference.empty()) {
                    error = "the selected symbol has no reference designator";
                    return std::nullopt;
                }
                // build the current expression from the symbol reference
                target.expression = "I(" + reference + ")";
                target.item_id = symbol.id().value();
                target.anchor = symbol.position();
                return target;
            }
        }
        // report the unsupported selection
        error = "the selected item cannot be probed";
        return std::nullopt;
    }
    catch (const std::exception& exception) {
        // report the failed KiCad request
        error = exception.what();
        return std::nullopt;
    }
}

std::optional<std::string> KiCadProbe::net_for_item(const kiapi::common::types::DocumentSpecifier& document, const std::string& item_id, std::string& error) {
    try {
        // request the live schematic netlist
        kiapi::schematic::commands::GetSchematicNetlist command;
        *command.mutable_document() = document;
        const auto response = m_connection.request<kiapi::schematic::commands::SchematicNetlistResponse>(command);
        // find the net containing the selected item
        for (const kiapi::schematic::types::SchematicNet& net : response.nets()) {
            // inspect every sheet the net touches
            for (const kiapi::schematic::types::SchematicNetSheetContents& sheet : net.sheets()) {
                // inspect every item on the sheet
                for (const kiapi::common::types::KIID& id : sheet.items()) {
                    // return the SPICE net name of the matching item
                    if (id.value() == item_id)
                        return spice_net_name(net.name());
                }
            }
        }
        // report the disconnected selection
        error = "the selected item is not connected to a schematic net";
        return std::nullopt;
    }
    catch (const std::exception& exception) {
        // report the failed netlist query
        error = exception.what();
        return std::nullopt;
    }
}

bool KiCadProbe::write_annotation(const KiCadProbeTarget& target, const KiCadProbeAnnotation& annotation, std::string& error) {
    try {
        // query the existing schematic text items
        kiapi::common::commands::GetItems query;
        *query.mutable_header()->mutable_document() = target.document;
        query.add_types(kiapi::common::types::KOT_SCH_TEXT);
        const auto existing_response = m_connection.request<kiapi::common::commands::GetItemsResponse>(query);
        // find an annotation already carrying the same expression and operation
        std::optional<kiapi::schematic::types::SchematicText> existing;
        // inspect every returned item
        for (const google::protobuf::Any& any : existing_response.items()) {
            // inspect a schematic text item
            kiapi::schematic::types::SchematicText item;
            // ignore other item types
            if (!any.UnpackTo(&item))
                continue;
            // match the annotation this probe owns
            if (has_property(item, "xyce.expression", annotation.expression) && has_property(item, "xyce.measure", annotation.operation)) {
                existing = item;
                break;
            }
        }
        // begin one atomic annotation change
        kiapi::common::commands::BeginCommit begin;
        *begin.mutable_header()->mutable_document() = target.document;
        const auto begin_response = m_connection.request<kiapi::common::commands::BeginCommitResponse>(begin);
        const kiapi::common::types::KIID commit_id = begin_response.id();
        // update the existing annotation or create a new one
        bool created = false;
        // drop the commit when the item write fails
        try {
            // update the existing annotation when it exists
            if (existing.has_value()) {
                // build the updated item
                kiapi::schematic::types::SchematicText updated = *existing;
                // refresh its visible text
                updated.mutable_text()->set_text(annotation.text);
                // keep the annotation out of simulations
                updated.set_exclude_from_sim(true);
                // refresh its probe properties
                write_properties(updated, annotation);
                // send the item update
                kiapi::common::commands::UpdateItems update;
                *update.mutable_header()->mutable_document() = target.document;
                update.mutable_header()->mutable_field_mask()->add_paths("text");
                update.mutable_header()->mutable_field_mask()->add_paths("exclude_from_sim");
                update.mutable_header()->mutable_field_mask()->add_paths("custom_properties");
                update.add_items()->PackFrom(updated);
                const auto update_response = m_connection.request<kiapi::common::commands::UpdateItemsResponse>(update);
                // reject a failed overall request
                if (update_response.status() != kiapi::common::types::IRS_OK || update_response.updated_items().empty() || update_response.updated_items().Get(0).status().code() != kiapi::common::commands::ISC_OK) {
                    // report the update failure
                    error = update_response.updated_items().empty() ? "KiCad refused the annotation update" : update_response.updated_items().Get(0).status().error_message();
                    // abandon the staged change
                    kiapi::common::commands::EndCommit drop;
                    *drop.mutable_header()->mutable_document() = target.document;
                    *drop.mutable_id() = commit_id;
                    drop.set_action(kiapi::common::commands::CMA_DROP);
                    (void)m_connection.request<kiapi::common::commands::EndCommitResponse>(drop);
                    return false;
                }
            }
            else {
                // build the new annotation item
                kiapi::schematic::types::SchematicText item;
                // fill its text and placement
                fill_annotation(item, target, annotation);
                // send the item creation
                kiapi::common::commands::CreateItems create;
                *create.mutable_header()->mutable_document() = target.document;
                create.add_items()->PackFrom(item);
                const auto create_response = m_connection.request<kiapi::common::commands::CreateItemsResponse>(create);
                // reject a failed overall request
                if (create_response.status() != kiapi::common::types::IRS_OK || create_response.created_items().empty() || create_response.created_items().Get(0).status().code() != kiapi::common::commands::ISC_OK) {
                    // report the creation failure
                    error = create_response.created_items().empty() ? "KiCad refused the annotation" : create_response.created_items().Get(0).status().error_message();
                    // abandon the staged change
                    kiapi::common::commands::EndCommit drop;
                    *drop.mutable_header()->mutable_document() = target.document;
                    *drop.mutable_id() = commit_id;
                    drop.set_action(kiapi::common::commands::CMA_DROP);
                    (void)m_connection.request<kiapi::common::commands::EndCommitResponse>(drop);
                    return false;
                }
                // remember that a new item was created
                created = true;
            }
        }
        catch (...) {
            // abandon the staged change on any exception
            try {
                // drop the commit best effort
                kiapi::common::commands::EndCommit drop;
                *drop.mutable_header()->mutable_document() = target.document;
                *drop.mutable_id() = commit_id;
                drop.set_action(kiapi::common::commands::CMA_DROP);
                (void)m_connection.request<kiapi::common::commands::EndCommitResponse>(drop);
            }
            catch (...) {
                // a failed rollback has no recovery path
            }
            // rethrow the original failure
            throw;
        }
        // commit the staged annotation change
        kiapi::common::commands::EndCommit commit;
        *commit.mutable_header()->mutable_document() = target.document;
        *commit.mutable_id() = commit_id;
        commit.set_action(kiapi::common::commands::CMA_COMMIT);
        commit.set_message(created ? "Xyce probe annotation" : "Xyce probe annotation updated");
        (void)m_connection.request<kiapi::common::commands::EndCommitResponse>(commit);
        // report success
        return true;
    }
    catch (const std::exception& exception) {
        // report the failed KiCad request
        error = exception.what();
        return false;
    }
}
