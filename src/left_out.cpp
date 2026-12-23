// Parts of RPCS3's interface that its core asks for and ps3-pogue has no use for: each says that it isn't there
#include "stdafx.h"

#include "Emu/Io/pad_config.h"
#include "Input/sdl_instance.h"
#include "Input/wiimote_handler.h"

cfg_input_configurations g_cfg_input_configs;

// RPCS3's own SDL, for a Logitech wheel: window.cpp has SDL to itself
sdl_instance::~sdl_instance() {}

sdl_instance& sdl_instance::get_instance()
{
	static sdl_instance instance;
	return instance;
}

bool sdl_instance::initialize() { return false; }
void sdl_instance::pump_events() {}

// A Wii remote as a light gun
wiimote_device::~wiimote_device() {}
wiimote_handler::wiimote_handler() {}
wiimote_handler::~wiimote_handler() {}

wiimote_handler* wiimote_handler::get_instance()
{
	static wiimote_handler instance;
	return &instance;
}

std::vector<wiimote_state> wiimote_handler::get_states() { return {}; }
