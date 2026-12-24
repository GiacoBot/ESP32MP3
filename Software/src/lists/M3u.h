#ifndef M3U_H
#define M3U_H

#include <string>
#include <vector>

// Playlist files made on a computer: a path for each line, and comments
// starting with '#'. Windows and Unix styles are both understood.
namespace M3u {

// The next path of the text, in UTF-8 and with '/' between the folders.
// Moves `pos` forward. False at the end.
bool next(const char*& pos, const char* end, std::string& path);

// Where on the card the file can be, the most likely place first. Players on
// a computer write "D:\Music\Album\Song.mp3" or "../Album/Song.mp3".
// `folder` is the one of the playlist: "" or "/Playlists".
std::vector<std::string> places(const std::string& path, const std::string& folder);

}  // namespace M3u

#endif  // M3U_H
