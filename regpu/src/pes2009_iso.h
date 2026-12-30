// [pes2009] The files of a game given as a disc image (.iso), read in place (pes2009_boot_screen.cpp).
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct Pes2009IsoFile
{
    std::string name; // lower case, "/" between folders: "pes09title.wmv" (PES 2009 keeps its files at the root)
    uint64_t offset;  // in the image
    uint32_t size;
};

// Every file of the image; false when it is not an Xbox 360 game image.
bool Pes2009IsoFiles(const std::wstring& iso, std::vector<Pes2009IsoFile>& files);
// [pes2009] One file of the image's root directory by name (case-insensitive), the root scanned linearly: for an
// image whose directory tree the walk above cannot follow. False when it is not there.
bool Pes2009IsoRootFile(const std::wstring& iso, const std::string& name, Pes2009IsoFile& file);
