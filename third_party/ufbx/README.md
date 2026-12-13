# ufbx

Vendored files come from ufbx v0.23.0 at commit `fcc5d6ba444cfd3eb80677dba5e37e493941abe5`. The project uses the MIT alternative in the included [upstream license](LICENSE). [Pinned source](https://github.com/ufbx/ufbx/tree/fcc5d6ba444cfd3eb80677dba5e37e493941abe5)

The local change to `ufbx.c` validates strict-mode UV indices before normalization so the importer can preserve FBX's explicit `-1` unmapped entries and reject malformed indices.

| File | SHA-256 |
|---|---|
| `ufbx.c` | `a68f99aa545cbeb3d1d8712040ab959c9cdb1f81832c9f127d74c496b2216c1e` |
| `ufbx.h` | `942481725372d2ac4da5e77a062b47c20054a3440e7ee09a6043f99fe1f130ed` |
| `LICENSE` | `0dd48ebadf52273c736256325c8f078c03c8bb4facee22a4122de0ad3f615391` |
