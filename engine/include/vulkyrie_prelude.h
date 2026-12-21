#pragma once

// Precompiled into every target, ahead of everything else in each plain (non-module) file. GCC rejects a file that
// imports a module and then includes a header that module already included; with the header here, that later
// #include is skipped by its include guard. Standard and third-party headers only: an engine header here would be
// parsed before the imports it depends on.

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <charconv>
#include <chrono>
#include <compare>
#include <concepts>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <latch>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <stack>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

// GLM - OpenGL Mathematics
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtx/norm.hpp>
#include <glm/gtx/string_cast.hpp>

// Third-party headers that engine headers include. A file that defines an implementation macro for one of these
// (`vulkan_memory_allocator_impl.cpp`) must skip the prelude, or the include guard drops the implementation.
#include <volk.h>
#include <vk_mem_alloc.h>
#include <glad/glad.h>
#include <GLFW/glfw3.h>
