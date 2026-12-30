#pragma once

#include <functional>
#include <vector>

#include "mailai/operations.h"

namespace mailai::catalog_detail {

// 一个数据源需要实现的邮件读取契约。新增来源只实现该契约并接入选择点。
struct MailCatalog {
    std::function<Result<std::vector<InboxItem>>(const InboxQuery&)> list;
    std::function<Result<Mail>(MailId)> find;
};

inline const MailCatalog* select_mail_catalog(
    DataSource source, const MailCatalog& demo, const MailCatalog& cache) noexcept {
    switch (source) {
        case DataSource::demo:
            return &demo;
        case DataSource::cache:
            return &cache;
    }
    return nullptr;
}

}  // namespace mailai::catalog_detail
