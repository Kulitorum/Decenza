#pragma once

// Computed from the old row in the write transaction, never inferred from
// the keys the editor happened to send.
enum class ShotUploadChange { None, DecentOnly, Both };
