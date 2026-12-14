#pragma once

namespace echelon::determinism {

// Requests D3DX reference math to reduce the risk of
// Intel vs. AMD co-op simulation desync.
bool apply_d3dx_ref_math();

} // namespace echelon::determinism
