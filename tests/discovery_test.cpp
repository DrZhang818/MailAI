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
        // 通配符查询可能返回空集或多条记录，改用有限的具体序号范围。
        check({}, 0, {"UID SEARCH UID *", "UID SEARCH 99981:100000"}, {header, tail}, newest);
        check(state,
            0,
            {"UID SEARCH UID *", "UID SEARCH 100000:100000"},
            {header + " 42 200000", "* SEARCH 200000"},
            {});
        check(state,
            0,
            {"UID SEARCH UID *", "UID SEARCH 100000:100000", "UID SEARCH UID 200001:200002"},
            {header, "* SEARCH 200002", "* SEARCH 200002"},
            {200002});
        int attempts = 0;
        const auto inconsistent = discover_uids({}, "qq", [&](const std::string&) {
            return parse_mailbox_snapshot(++attempts == 1 ? header : "* SEARCH", "qq", 77);
        });
        expect(!inconsistent && attempts == 2 &&
                   inconsistent.error().code == ErrorCode::protocol_error,
            "never accept a nonempty mailbox as empty");
        int queries = 0;
        const auto changed_status = discover_uids({}, "qq", [&](const std::string& command) {
            if (++queries == 1)
                return parse_mailbox_snapshot("* OK [UIDVALIDITY 77]\n* SEARCH 12", "qq");
            expect(command == inbox_status_command, "request count only when missing");
            return parse_inbox_status("* STATUS INBOX (UIDVALIDITY 78 MESSAGES 1)", "qq");
        });
        expect(!changed_status && queries == 2 &&
                   changed_status.error().code == ErrorCode::protocol_error,
            "do not combine status and search across mailbox identities");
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
