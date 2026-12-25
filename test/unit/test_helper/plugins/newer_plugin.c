/**
 * @file newer_plugin.c
 * @author Silmaen
 * @date 23/12/2026
 * Copyright (c) 2026 All rights reserved.
 * All modification must get authorization from the author.
 */

/* A plugin written in C and built for the next minor version of the engine: the engine refuses it. */

#include <app/plugin/PluginApi.h>

#include <stddef.h>

static const OwlPluginInfo g_info = {OWL_PLUGIN_API_MAJOR, OWL_PLUGIN_API_MINOR + 1, "test_newer", "1.0.0",
									 "Built for a later engine."};

OWL_PLUGIN_EXPORT const OwlPluginInfo* owlPluginInfo(void) { return &g_info; }

OWL_PLUGIN_EXPORT int owlPluginLoad(const OwlPluginHost* host) {
	if (host == NULL)
		return 0;
	host->log(host->plugin, OWL_LOG_ERROR, "A plugin of a later engine must not load.");
	return 1;
}
