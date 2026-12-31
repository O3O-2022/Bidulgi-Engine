#pragma once
    // Finished game UI parts (GUI-4, UIParts.cpp): one JSON object a line, as in a scene file.
    #include <string>
    #include <vector>

    namespace bdg {
    struct UIPart { const char* name; const char* lines; };
    const std::vector<UIPart>& UIParts();
    } // namespace bdg
    