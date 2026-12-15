#pragma once
#include "mm-slide-protocol.hpp"
namespace mm_slide {
// No compiled-in presentation content. Load one bounded trusted JSON document
// per request; the data bindings below are a deliberately closed scalar API.
std::string slide_directory();
std::vector<std::string> catalog(const std::string &directory);
// Throws std::runtime_error for a malformed document/binding/geometry.
std::string load(const std::string &directory,const std::string &id);
bool needs_measurements(const std::string &document,const Request &request);
mm_stream::Frame render(const std::string &document,const Request &request,
                        const std::vector<measurement::Record> &records);
} // namespace mm_slide
