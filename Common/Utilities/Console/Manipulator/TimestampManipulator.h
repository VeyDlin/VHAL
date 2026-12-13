#pragma once
#include <VHAL.h>


class TimestampManipulator {
public:
    enum class Format {
        Hms,        // HH:MM:SS
        Hmsm,       // HH:MM:SS:MS
        Auto        // Automatically add days/months/years if needed
    };
    
private:
    Format format;
    
public:
    TimestampManipulator(Format fmt = Format::Auto) : format(fmt) {}
    
    Format getFormat() const { return format; }
};
