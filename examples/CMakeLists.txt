# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

add_subdirectory(integrations)

# The warehouse throws, as real client libraries do, so it needs exceptions.
if(WATCHTOWER_EXCEPTIONS)
    add_subdirectory(warehouse)
endif()
