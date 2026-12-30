#include "demo_catalog.h"

namespace mailai::catalog_detail {
namespace {

const std::vector<Account>& demo_accounts() {
    static const std::vector<Account> accounts{
        {"school", "学校邮箱", "student@school.example"}, {"qq", "QQ邮箱", "student@qq.example"}
    };
    return accounts;
}

const std::vector<Mail>& demo_mails() {
    static const auto mails = [] {
        std::vector<Mail> samples{
            {44, "school", "library@school.example", "图书馆通知", "请按时归还图书", 100},
            {43, "qq", "recruiter@example.com", "实习通知", "请确认面试时间", 200},
            {42, "school", "course@school.example", "课程通知", "请查看课程安排", 200}
        };
        for (auto& mail : samples) {
            const auto raw = "From: " + mail.sender + "\r\nSubject: " + mail.subject +
                             "\r\nContent-Type: text/plain; charset=UTF-8\r\n\r\n" + mail.body;
            mail.raw_size_bytes = raw.size();
        }
        return samples;
    }();
    return mails;
}

}  // namespace

MailCatalog make_demo_catalog() {
    return {
        .list =
            [](const InboxQuery& query) {
                return list_inbox(demo_accounts(), demo_mails(), query);
            },
        .find = [](MailId id) { return find_mail(demo_mails(), id); }
    };
}

}  // namespace mailai::catalog_detail
