#pragma once

#include "mail_catalog.h"

namespace mailai::catalog_detail {

MailCatalog make_cache_catalog(const Environment& env);

Result<AttachmentSnapshot> read_cached_attachment(
    const Environment& env, MailId id, AttachmentRead mode);

}  // namespace mailai::catalog_detail
