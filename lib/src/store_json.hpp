#pragma once
// Shared JSON helpers for Store reducers and SubscriptionQuery (store.cpp, inbox.cpp, view.cpp). Internal.
#include "json_util.hpp"
#include "sub0canvas/inbox.hpp"
#include "sub0canvas/store.hpp"

#include <string>
#include <string_view>
#include <utility>

namespace sub0canvas {

/// Event stamp (writer, lamport, timestamp) shared across store and review reducers.
inline Stamp stampOf(const Event& e) { return {e.writer, e.lamport, e.time}; }

/// Runs `fn` over `e.payload` as a JSON object; false (and increments `s.skipped`) when it is not a readable object.
template <class F>
inline bool readPayload(StoreState& s, const Event& e, F&& fn)
{
    try {
        json::withObject(e.payload, fn);
        return true;
    } catch (const simdjson::simdjson_error&) {
        ++s.skipped;
        return false;
    }
}

/// Writes a `Query::NameSet` member array under `key`.
inline void writeNameSet(json::Writer& w, std::string_view key, const Query::NameSet& set)
{
    w.key(key).beginArray();
    for (const std::string& s : set) w.str(s);
    w.endArray();
}

/// Writes `q` as a JSON object; `writers` is omitted when empty so existing queries keep their bytes.
inline void writeSubscriptionQuery(json::Writer& w, const SubscriptionQuery& q)
{
    w.beginObject();
    writeNameSet(w, "layers", q.layers);
    writeNameSet(w, "kinds", q.kinds);
    writeNameSet(w, "tags", q.tags);
    writeNameSet(w, "states", q.states);
    writeNameSet(w, "sources", q.sources);
    writeNameSet(w, "blocks", q.blocks);
    writeNameSet(w, "paths", q.paths);
    writeNameSet(w, "events", q.events);
    if (!q.writers.empty()) writeNameSet(w, "writers", q.writers);
    w.kv("text", q.text);
    w.key("hiddenTagPrefixes").beginArray();
    for (const std::string& p : q.hiddenTagPrefixes) w.str(p);
    w.endArray().endObject();
}

/// Reads a `SubscriptionQuery` JSON object into `q`.
inline void readSubscriptionQueryObject(simdjson::ondemand::object& obj, SubscriptionQuery& q)
{
    q.hiddenTagPrefixes.clear();   // a payload that names none means none; the default only applies to a query made in code
    for (auto f : obj) {
        const std::string_view k = json::keyOf(f);
        auto fv = f.value();
        auto into = [&](Query::NameSet& set) { json::readStrings(fv.get_array(), [&](std::string s) { set.insert(std::move(s)); }); };
        if (k == "layers") into(q.layers);
        else if (k == "kinds") into(q.kinds);
        else if (k == "tags") into(q.tags);
        else if (k == "states") into(q.states);
        else if (k == "sources") into(q.sources);
        else if (k == "blocks") into(q.blocks);
        else if (k == "paths") into(q.paths);
        else if (k == "events") into(q.events);
        else if (k == "writers") into(q.writers);
        else if (k == "text") q.text = json::toString(fv);
        else if (k == "hiddenTagPrefixes") json::readStrings(fv.get_array(), [&](std::string s) { q.hiddenTagPrefixes.push_back(std::move(s)); });
    }
}

/// Reads a `SubscriptionQuery` JSON value into `q`.
inline void readSubscriptionQuery(simdjson::ondemand::value v, SubscriptionQuery& q)
{
    simdjson::ondemand::object obj = v.get_object();
    readSubscriptionQueryObject(obj, q);
}

}  // namespace sub0canvas
