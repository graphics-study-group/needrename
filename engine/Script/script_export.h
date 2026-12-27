#ifndef SCRIPT_EXPORT_H
#define SCRIPT_EXPORT_H

/**
 * @file
 * @brief Symbol visibility for the EngineScript library.
 */
#if defined(_WIN32) && !defined(SCRIPT_STATIC)
#ifdef SCRIPT_DLL_EXPORTS
#define SCRIPT_API __declspec(dllexport)
#else
#define SCRIPT_API __declspec(dllimport)
#endif
#else
#define SCRIPT_API
#endif

#endif
