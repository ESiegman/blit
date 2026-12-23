#pragma once
// A picture put into a document: the name its file gets beside it, the
// Markdown that links it, what kind of picture some bytes are; and the
// other way, the file a picture in a text is. Text in, text out:
// apppicturelink.cpp takes the picture from the clipboard or a drop, and
// writes it.
#include <functional>
#include <string>
#include <string_view>

namespace blit {

// The kind of picture these bytes are, as a file's ending: "png", "jpg",
// "gif", "webp", "tiff", "bmp"; "" none of them.
std::string_view picture_kind(std::string_view bytes);

// The file a picture from the clipboard becomes, for the document
// "notes/Lab 3.md": "Lab 3-1.png", the first number that is free.
std::string picture_new_name(std::string_view document, std::string_view ending, const std::function<bool(const std::string& name)>& taken);
// The name a file dropped into it keeps beside it, numbered when another is
// called so: "plot.png", "plot-2.png".
std::string picture_copy_name(std::string_view file, const std::function<bool(const std::string& name)>& taken);

// A file's path from a folder, if it is in it ("img/plot.png"), "" if not.
std::string path_under(std::string_view file, std::string_view folder);

// The Markdown for it: ![plot](img/plot%201.png), what stands for it its
// name without its ending.
std::string picture_link(std::string_view relative);

// The files of a clipboard's text/uri-list (file:// ones alone).
std::string uri_list_file(std::string_view list);

// The file a picture in a text is (relative to the folder of the file the
// text is in, `base`), or "" if it is not one to read: on the web (unless
// `web`: then its address), or in the text itself (data:).
std::string picture_source(const std::string& base, std::string_view src, bool web);

}  // namespace blit
