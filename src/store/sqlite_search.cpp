#include "sqlite_search.h"

#include "sqlite_rows.h"

namespace mailai::store_detail {
namespace {

template <typename T>
SqlValue parameter(const std::optional<T>& value) {
    if (!value)
        return nullptr;
    return SqlValue{*value};
}

void append_attachment_filter(std::string& sql, const InboxQuery& q) {
    if (!q.attachment_rows && !q.attachment.active() && !q.has_attachment)
        return;
    // 邮件结果用 EXISTS 避免重复，附件结果按实际序号逐项分页。
    if (!q.attachment_rows) {
        sql += q.has_attachment.value_or(true) ? " AND EXISTS" : " AND NOT EXISTS";
        sql += " (SELECT 1 FROM attachments f WHERE f.mail_id=m.id";
    }
    const auto& filter = q.attachment;
    if (filter.name)
        sql += " AND instr(lower(f.name),lower(?9))>0";
    if (filter.type) {
        if (filter.type->ends_with("/*"))
            sql += " AND instr(lower(f.media_type),lower(substr(?10,1,length(?10)-1)))=1";
        else if (filter.type->contains('/'))
            sql += " AND f.media_type=?10 COLLATE NOCASE";
        else
            sql +=
                " AND (substr(f.media_type,-length(?10)-1)=('/'||?10) COLLATE NOCASE"
                " OR substr(f.name,-length(?10)-1)=('.'||?10) COLLATE NOCASE)";
    }
    if (filter.size.min)
        sql += " AND f.size_bytes>=?11";
    if (filter.size.max)
        sql += " AND f.size_bytes<=?12";
    if (!q.attachment_rows)
        sql += ")";
}

}  // namespace

Result<std::vector<InboxItem>> search_inbox(const SqlContext& context, const InboxQuery& q) {
    std::string sql =
        "SELECT m.id,m.account_id,a.display_name,m.sender,m.subject,m.received_at_utc,"
        "m.parse_state,m.historical";
    if (q.attachment_rows)
        sql += ",f.ordinal,f.name,f.media_type,f.size_bytes";
    sql += " FROM messages m JOIN accounts a ON a.id=m.account_id";
    if (q.attachment_rows)
        sql += " JOIN attachments f ON f.mail_id=m.id";
    sql += " WHERE 1";
    if (q.account_id)
        sql += " AND m.account_id=?1";
    if (q.keyword && !q.keyword->empty()) {
        // 纯中文关键字无需对整封正文做大小写转换。
        constexpr std::string_view letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
        if (q.keyword->find_first_of(letters) == std::string::npos)
            sql += " AND (instr(m.sender,?2)>0 OR instr(m.subject,?2)>0 OR instr(m.body,?2)>0)";
        else
            sql +=
                " AND (instr(lower(m.sender),lower(?2))>0 OR instr(lower(m.subject),lower(?2))>0"
                " OR instr(lower(m.body),lower(?2))>0)";
    }
    if (q.sender)
        sql += " AND instr(lower(m.sender),lower(?3))>0";
    if (q.subject)
        sql += " AND instr(lower(m.subject),lower(?4))>0";
    if (q.since)
        sql += " AND m.received_at_utc>=?5";
    if (q.until)
        sql += " AND m.received_at_utc<?6";
    if (q.size.min)
        sql += " AND length(m.raw)>=?7";
    if (q.size.max)
        sql += " AND length(m.raw)<=?8";
    append_attachment_filter(sql, q);
    sql += q.order == InboxOrder::id ? " ORDER BY m.id" : " ORDER BY m.received_at_utc DESC,m.id";
    if (q.attachment_rows)
        sql += ",f.ordinal";
    sql += " LIMIT ?13 OFFSET ?14";
    return context.query_all(sql,
        {parameter(q.account_id),
            parameter(q.keyword),
            parameter(q.sender),
            parameter(q.subject),
            parameter(q.since),
            parameter(q.until),
            parameter(q.size.min),
            parameter(q.size.max),
            parameter(q.attachment.name),
            parameter(q.attachment.type),
            parameter(q.attachment.size.min),
            parameter(q.attachment.size.max),
            q.limit.value_or(-1),
            q.offset},
        [&](const SqlRow& row) { return decode_inbox_item(row, q.attachment_rows); });
}

}  // namespace mailai::store_detail
