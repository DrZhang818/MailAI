#pragma once

#include <iosfwd>
#include <vector>

#include "cli_terminal.h"
#include "mailai/operations.h"

namespace mailai::cli {

std::string display_time(std::int64_t seconds, bool compact = false);
void print_help(std::ostream& out);
void print_error(std::ostream& err, const Error& error);
void print_inbox(std::ostream& out,
    DataSource source,
    const std::vector<InboxItem>& items,
    const TerminalOptions& terminal);
void print_attachment_hits(std::ostream& out, const std::vector<InboxItem>& items);
void print_attachment_list(std::ostream& out, const std::vector<AttachmentInfo>& items);
void print_saved_attachment(std::ostream& out, const std::filesystem::path& path);
void print_mail(
    std::ostream& out, DataSource source, const Mail& mail, const TerminalOptions& terminal);
void print_sync_summary(std::ostream& out, std::ostream& err, const SyncSummary& summary);

}  // namespace mailai::cli
