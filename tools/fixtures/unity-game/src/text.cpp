// No afterhours and no PCH, on purpose: plain sources never join a unity
// group, and this is the one the CI fixture can point at.

namespace game {

const char *plain_text() { return "plain"; }

} // namespace game
