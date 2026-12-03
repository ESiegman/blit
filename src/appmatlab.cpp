// MATLAB's files in the editor (milestone 25): a live script (.mlx) shown
// read-only as the script it holds (mlx.hpp).
#include "app.hpp"
#include "mlx.hpp"

namespace blit {

// (Any thread: the file read at launch is read on a loader thread.) The
// live script's bytes, just read into the tab, made its script, read-only;
// what is wrong with one that cannot be read, said in its place.
void App::mlx_load(Doc& d) {
    std::string script, why;
    if (!mlx_script(d.ed.buf.text(0, d.ed.buf.size()), &script, &why)) script = "% This live script could not be read: " + why + "\n";
    d.ed.open_bytes(d.ed.path, script);
    d.ed.mark_saved();
    d.mlx = d.read_only = true;
}

}  // namespace blit
