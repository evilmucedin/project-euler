#pragma once

#include <vector>

// High-performance pure C++ sort for std::vector<int>
// (branchless merge networks + sample-guided adaptive radix/counting sort).
void sortIntsRu(std::vector<int>& v);
