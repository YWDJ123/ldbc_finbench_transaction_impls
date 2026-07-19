/**
 * Copyright 2022 AntGroup CO., Ltd.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 * http://www.apache.org/licenses/LICENSE-2.0
 */

#include <exception>
#include <queue>
#include <unordered_set>
#include <vector>
#include "lgraph/lgraph.h"
#include "lgraph/lgraph_edge_iterator.h"
#include "lgraph/lgraph_result.h"
#include "lgraph/lgraph_types.h"
#include "lgraph/lgraph_utils.h"
#include "tools/json.hpp"

using namespace lgraph_api;
using json = nlohmann::json;

template <typename EIT>
class LabeledEdgeIterator {
 public:
    LabeledEdgeIterator(EIT&& eit, const int64_t src, const int64_t dst,
                        const std::vector<int16_t>& lids, int64_t per_node_limit)
        : eit_(std::move(eit)) {
        if (lids.empty()) {
            valid_ = false;
            return;
        }
        valid_ = true;
        lid_pos_ = 0;
        lids_ = lids;
        src_ = src;
        dst_ = dst;
        per_node_limit_ = per_node_limit;
        count_ = 1;
        eit_.Goto(EdgeUid(src_, dst_, lids_[lid_pos_], 0, 0), true);
        while (!_IsCurLabelValid() && _NextLabel()) {
        }
    }

    bool IsValid() { return valid_; }

    void Next() {
        count_ += 1;
        eit_.Next();
        while (!_IsCurLabelValid() && _NextLabel()) {
        }
    }

    EIT& Eit() { return eit_; }

 private:
    bool _IsCurLabelValid() {
        return lid_pos_ < lids_.size() && eit_.IsValid() && eit_.GetLabelId() == lids_[lid_pos_] &&
               (per_node_limit_ < 0 || count_ <= per_node_limit_);
    }

    bool _NextLabel() {
        count_ = 1;
        if (++lid_pos_ >= lids_.size()) {
            valid_ = false;
            return valid_;
        }
        eit_.Goto(EdgeUid(src_, dst_, lids_[lid_pos_], 0, 0), true);
        return true;
    }

    EIT eit_;
    bool valid_;
    int64_t src_, dst_;
    int64_t per_node_limit_;
    size_t count_;
    size_t lid_pos_;
    std::vector<int16_t> lids_;
};

typedef LabeledEdgeIterator<OutEdgeIterator> LabeledOutEdgeIterator;

extern "C" bool Process(GraphDB& db, const std::string& request, std::string& response) {
    static const std::string ACCOUNT_LABEL = "Account";
    static const std::string ACCOUNT_ID = "id";
    static const std::string TRANSFER_LABEL = "transfer";
    static const std::string TIMESTAMP = "timestamp";

    lgraph_api::Result api_result({{"len", LGraphType::INTEGER}});
    auto record = api_result.MutableRecord();
    int64_t src_id, dst_id, start_time, end_time;
    try {
        json input = json::parse(request);
        parse_from_json(src_id, "srcId", input);
        parse_from_json(dst_id, "dstId", input);
        parse_from_json(start_time, "startTime", input);
        parse_from_json(end_time, "endTime", input);
    } catch (std::exception& e) {
        record->Insert("len", FieldData::Int64(-1));
        response = api_result.Dump();
        return false;
    }

    try {
        auto txn = db.CreateReadTxn();
        auto src = txn.GetVertexByUniqueIndex(ACCOUNT_LABEL, ACCOUNT_ID, FieldData(src_id));
        auto dst = txn.GetVertexByUniqueIndex(ACCOUNT_LABEL, ACCOUNT_ID, FieldData(dst_id));
        if (!src.IsValid() || !dst.IsValid()) {
            record->Insert("len", FieldData::Int64(-1));
            response = api_result.Dump();
            return true;
        }

        const int64_t dst_vid = dst.GetId();
        std::vector<int16_t> transfer_lids = {
            (int16_t)txn.GetEdgeLabelId(TRANSFER_LABEL),
        };
        std::queue<std::pair<int64_t, int64_t>> q;
        std::unordered_set<int64_t> visited;
        q.push({src.GetId(), 0});
        visited.insert(src.GetId());

        int64_t answer = -1;
        while (!q.empty() && answer < 0) {
            auto cur = q.front();
            q.pop();
            auto vit = txn.GetVertexIterator();
            vit.Goto(cur.first);
            for (auto eit = LabeledOutEdgeIterator(vit.GetOutEdgeIterator(), vit.GetId(), 0, transfer_lids, -1);
                 eit.IsValid(); eit.Next()) {
                int64_t ts = eit.Eit().GetField(TIMESTAMP).AsInt64();
                if (ts <= start_time || ts >= end_time)
                    continue;
                int64_t next = eit.Eit().GetDst();
                if (next == dst_vid) {
                    answer = cur.second + 1;
                    break;
                }
                if (visited.insert(next).second)
                    q.push({next, cur.second + 1});
            }
        }

        record->Insert("len", FieldData::Int64(answer));
        response = api_result.Dump();
        return true;
    } catch (std::exception& e) {
        record->Insert("len", FieldData::Int64(-1));
        response = api_result.Dump();
        return true;
    } catch (...) {
        record->Insert("len", FieldData::Int64(-1));
        response = api_result.Dump();
        return true;
    }
}
