#pragma once
#include "shared/protocol/frame.hpp"
#include <string>
ldm::Json dispatch(const ldm::Json &request, const std::string &connection);
