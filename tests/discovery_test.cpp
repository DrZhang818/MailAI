#include <iostream>
#include <limits>
#include <string>
#include <vector>

#include "mail/imap_protocol.h"
#include "test_support.h"

namespace {
using namespace mailai;
using namespace mailai::imap_detail;

void check(const SyncState& state,
    std::size_t history,
    std::vector<std::string> commands,
    std::vector<std::string> responses,
    const std::vector<std::uint32_t>& expected,
    std::size_t known = 0) {
    std::size_t i = 0;
    auto result =
        discover_uids({state, 20, history, known}, "school", [&](const std::string& command) {
            expect(command == commands.at(i), "unexpected IMAP discovery command");
            auto page = parse_mailbox_snapshot(responses.at(i), "school", i ? 77 : 0);
            ++i;
            return page;
        });
    expect(result && result->uids == expected && commands.size() == i, "unexpected UID range");
}
}  // namespace

int main() {
    try {
        const std::string header = "* 100000 EXISTS\r\n* OK [UIDVALIDITY 77]\r\n* SEARCH";
        const SyncState state{77, 200000, {}, {}};
        std::vector<std::uint32_t> newest;
        std::string tail = "* SEARCH";
        for (std::uint32_t i = 99981; i <= 100000; ++i) {
            newest.push_back(2 * i);
            tail += " " + std::to_string(2 * i);
        }
        check(
            {}, 0, {"UID SEARCH UID *", "UID SEARCH 99981:*"}, {header + " 200000", tail}, newest);
        check(state, 0, {"UID SEARCH UID *"}, {header + " 200000"}, {});
        check(state,
            0,
            {"UID SEARCH UID *", "UID SEARCH UID 200001:4294967295"},
            {header + " 200002", "* SEARCH 200002 200000 200002"},
            {200002});
        check({76, 1, {}, {}},
            0,
            {"UID SEARCH UID *", "UID SEARCH 99981:*"},
            {header + " 200000", tail},
            newest);
        check({77, UINT32_MAX, {}, {}}, 0, {"UID SEARCH UID *"}, {header + " 200000"}, {});
        check({}, 0, {"UID SEARCH UID *"}, {"* 0 EXISTS\n* OK [UIDVALIDITY 77]\n* SEARCH"}, {});
        check(state,
            2,
            {"UID SEARCH UID *", "UID SEARCH UID 200001:4294967295", "UID SEARCH 99978:99999"},
            {header + " 200002", "* SEARCH 200002", "* SEARCH 8 6 8"},
            {6, 8, 200002},
            20);
        check(state,
            2,
            {"UID SEARCH UID *", "UID SEARCH 99979:100000"},
            {header + " 200000", "* SEARCH 8 6 8"},
            {6, 8},
            20);
        check(state,
            SIZE_MAX,
            {"UID SEARCH UID *", "UID SEARCH 1:100000"},
            {header + " 200000", tail},
            newest);
        int calls = 0;
        const auto changed = discover_uids({}, "school", [&](const std::string&) {
            return parse_mailbox_snapshot(
                ++calls == 1 ? header + " 200000" : "* OK [UIDVALIDITY 78]\n* SEARCH 1", "school");
        });
        expect(!changed && calls == 2, "do not mix mailbox identities across requests");
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
