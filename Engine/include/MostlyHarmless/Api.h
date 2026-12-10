#pragma once

#if defined(_WIN32)
#if defined(MH_ENGINE_EXPORTS)
#define MH_API __declspec(dllexport)
#else
#define MH_API __declspec(dllimport)
#endif
#else
#define MH_API
#endif
