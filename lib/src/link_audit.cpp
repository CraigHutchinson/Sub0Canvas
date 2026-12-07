#include "sub0canvas/store.hpp"

#include <algorithm>
#include <unordered_set>

namespace sub0canvas {

namespace {

using Item = const StoredItem*;

struct RuleFacts
{
    std::unordered_set<Item> outgoing, incoming, pendingOutgoing;
    std::unordered_map<Item, std::vector<Item>> edges;
};

bool allowsLayer(const std::set<std::string, std::less<>>& layers, std::string_view name)
{
    return layers.empty() || layers.contains(name);
}

// The ordered roots and neighbours give stable findings. Keep the traversal stack
// on the heap: an audit may walk a chain as long as the whole document.
void reportCycles(std::span<Item const> selected, const RuleFacts& facts, std::string_view kind,
                  std::vector<LinkFinding>& out)
{
    struct Frame { Item item; std::size_t next = 0; };
    std::unordered_set<Item> active, done;
    std::vector<Frame> stack;
    for (Item root : selected) {
        if (done.contains(root) || !facts.edges.contains(root)) continue;
        stack.push_back({root});
        active.insert(root);
        while (!stack.empty()) {
            Frame& frame = stack.back();
            const auto found = facts.edges.find(frame.item);
            if (found == facts.edges.end() || frame.next == found->second.size()) {
                active.erase(frame.item);
                done.insert(frame.item);
                stack.pop_back();
                continue;
            }
            Item target = found->second[frame.next++];
            if (active.contains(target))
                out.push_back({frame.item->item.key, std::string(kind), target->item.key, LinkIssue::cycle});
            else if (!done.contains(target)) {
                active.insert(target);
                stack.push_back({target});
            }
        }
    }
}

}  // namespace

std::vector<LinkFinding> Store::auditLinks(const Query& selection, const LinkHealthContext& context) const
{
    auto selected = items(selection);
    if (context.inScope)
        std::erase_if(selected, [&](Item item) { return !context.inScope(item->item.key); });
    const std::unordered_set<Item> visible(selected.begin(), selected.end());
    LinkHealthContext scope;
    scope.resolves = context.resolves;
    scope.inScope = [&](std::string_view key) {
        if (context.inScope && !context.inScope(key)) return false;
        const Item target = item(key);
        return !target || visible.contains(target);
    };

    std::map<std::string_view, RuleFacts> facts;
    for (const auto& [kind, rule] : linkPolicy().kinds)
        if (rule.acyclic || !rule.requiredIncoming.empty() || !rule.requiredOutgoing.empty()) facts.try_emplace(kind);

    std::vector<LinkFinding> findings;
    for (Item source : selected) {
        if (source->state == ItemState::dropped) continue;
        for (std::size_t slot = 0; slot < source->links.size(); ++slot) {
            const auto& link = source->links[slot];
            const auto health = linkHealth(link, linkReceipt(*source, slot), scope);
            const auto audited = facts.find(link.kind);
            if (health == LinkHealth::elsewhere) {
                if (audited != facts.end()) audited->second.pendingOutgoing.insert(source);
                continue;
            }
            const auto add = [&](LinkIssue issue) { findings.push_back({source->item.key, link.kind, link.key, issue}); };
            const auto& rule = linkPolicy().rule(link.kind);
            if (health == LinkHealth::stale) add(LinkIssue::stale);
            if (rule.targetRequired && health == LinkHealth::missing) add(LinkIssue::missing);
            if (rule.targetRequired && health == LinkHealth::retired) add(LinkIssue::retired);
            const Item target = item(link.key);
            const bool validSource = allowsLayer(rule.sources, source->item.layer);
            const bool validTarget = !target || allowsLayer(rule.targets, target->item.layer);
            if (!validSource) add(LinkIssue::sourceLayer);
            if (!validTarget) add(LinkIssue::targetLayer);
            if (audited != facts.end() && target && health != LinkHealth::retired && validSource && validTarget) {
                auto& ruleFacts = audited->second;
                ruleFacts.outgoing.insert(source);
                ruleFacts.incoming.insert(target);
                if (rule.acyclic) ruleFacts.edges[source].push_back(target);
            }
        }
    }

    for (const auto& [kind, ruleFacts] : facts) {
        const auto& rule = linkPolicy().rule(kind);
        for (Item subject : selected) {
            if (subject->state == ItemState::dropped) continue;
            if (rule.requiredOutgoing.contains(subject->item.layer) &&
                !ruleFacts.outgoing.contains(subject) && !ruleFacts.pendingOutgoing.contains(subject)) {
                findings.push_back({subject->item.key, std::string(kind), {}, LinkIssue::requiredOutgoing});
            }
            if (!rule.requiredIncoming.contains(subject->item.layer) || ruleFacts.incoming.contains(subject)) continue;
            const auto inbound = state().backlinks.find(subject->item.key);
            const bool elsewhere = inbound != state().backlinks.end() &&
                std::ranges::any_of(inbound->second, [&](const Backlink& edge) {
                    return edge.kind == kind && !visible.contains(item(edge.fromKey));
                });
            if (!elsewhere) findings.push_back({subject->item.key, std::string(kind), {}, LinkIssue::requiredIncoming});
        }
        if (rule.acyclic) reportCycles(selected, ruleFacts, kind, findings);
    }
    return findings;
}

}  // namespace sub0canvas
