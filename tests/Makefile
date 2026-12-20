# Makefile for afterhours automated tests
#
# Usage:
#   make        - Build all tests
#   make test   - Build and run all tests (JOBS=4 test processes)
#   make test-shards - list the backend/configuration shards
#   make test-shard SHARD=none-ui-1
#   make test-affected BASE=HEAD - only what the .d graph says changed
#   make win-vulkan - Cross-build sokol tests for Windows/Vulkan -> output/win/*.exe
#   make clean  - Remove test binaries

CXX := clang++
CXXFLAGS := -std=c++20 -Wall -Wextra -g
# Backend and E2E defines are empty, not 1: everything tests defined(), a
# source that defines one empty then matches instead of warning, and one
# configuration does not hash to two PCHs by spelling.
CXXFLAGS_RAYLIB := $(CXXFLAGS) -DAFTER_HOURS_USE_RAYLIB=

# Homebrew prefix differs per machine (/opt/homebrew on Apple-Silicon default,
# ~/homebrew for a per-user install). Auto-detect via `brew --prefix raylib`
# and fall back to the classic Cellar path. Override on the CLI if needed:
#   make RAYLIB_PREFIX=/path/to/raylib
RAYLIB_PREFIX := $(shell brew --prefix raylib 2>/dev/null)
ifeq ($(RAYLIB_PREFIX),)
    RAYLIB_PREFIX := /opt/homebrew/Cellar/raylib/5.5
endif
RAYLIB_INCLUDE := $(RAYLIB_PREFIX)/include
RAYLIB_LIB := $(RAYLIB_PREFIX)/lib
# fmt is header-only here; its headers live under the Homebrew include dir.
BREW_PREFIX := $(shell brew --prefix 2>/dev/null)
ifeq ($(BREW_PREFIX),)
    BREW_PREFIX := /opt/homebrew
endif
# Pin <afterhours/...> to THIS checkout regardless of the directory's name.
# A bare `-isystem ../..` resolves <afterhours/...> to the *parent* of the
# checkout dir, which only works when the checkout is literally named
# `afterhours`. In a git worktree (or any differently-named clone) that silently
# picks up a *sibling* `afterhours` checkout, so tests compile against the wrong
# source. Generate a private include dir containing a symlink named exactly
# `afterhours` -> this checkout root, and use it as the sole afterhours root.
AFTERHOURS_ROOT := $(realpath ..)
# One for the whole repo, so tests and examples with the same flags share a PCH.
INCLUDE_ROOT := $(AFTERHOURS_ROOT)/output/.afh-include
$(shell mkdir -p $(INCLUDE_ROOT) && ln -sfn $(AFTERHOURS_ROOT) $(INCLUDE_ROOT)/afterhours)

# Emits a .d beside each binary listing the headers it pulled in. Without this,
# editing a header rebuilds nothing and you test a stale binary.
#
# -MD, not -MMD: the afterhours headers arrive via -isystem (see INCLUDE_ROOT
# below), which makes them system headers, and -MMD omits those by definition.
# With -MMD the dep files come out not mentioning a single afterhours header —
# tracking that silently does nothing. The cost is SDK headers in the .d too.
DEPFLAGS := -MD -MP

INCLUDES := -isystem $(INCLUDE_ROOT) -isystem $(AFTERHOURS_ROOT)/vendor -isystem $(BREW_PREFIX)/include
INCLUDES_RAYLIB := -I$(RAYLIB_INCLUDE) $(INCLUDES)

UNAME_S := $(shell uname -s)
ifeq ($(UNAME_S),Darwin)
    LDFLAGS_RAYLIB := $(RAYLIB_LIB)/libraylib.a -framework OpenGL -framework CoreFoundation -framework Cocoa -framework IOKit -framework CoreGraphics -framework CoreVideo -framework QuartzCore -framework CoreAudio -lobjc
else ifeq ($(UNAME_S),Linux)
    LDFLAGS_RAYLIB := -L$(RAYLIB_LIB) -lraylib -lGL -lX11 -lEGL
endif

# All build products land in the repo-wide output/ dir (see
# examples/catalog/common.mk) instead of littering the source tree.
OUT := $(realpath ..)/output
$(shell mkdir -p $(OUT))

# Objects, shared implementation objects and per-configuration PCHs.
#
# Every test used to compile and link in one command, so sokol_impl.cc was
# compiled 38 times and files.cpp 34, there was no object for a cache to
# hit, and a multi-TU rule's .d covered only the last file clang saw. Now a
# test is one object, the implementation TUs are one object per
# configuration, and tools/ah_compile.py reads the compile it was handed to
# decide whether a PCH is honest for it. The flags stay here, in the
# target-specific variables below, because a second copy of this matrix in a
# script is a second place to be wrong: plain flags alone hide the none
# backend (the harness), sokol (the source) and raylib (src/config.h).
# AH_PCH=0 turns the PCH off and changes nothing else;
# AH_PCH_VERBOSE=1 says what each file got and why.
PYTHON3 ?= python3
AH_COMPILE := $(PYTHON3) $(AFTERHOURS_ROOT)/tools/ah_compile.py --pch-dir $(OUT)/pch
OBJ := $(OUT)/obj/tests
IMPL := $(OUT)/obj/tests-impl

# One per configuration, with the flags its consumers actually used, minus
# fixture paths. files.cpp is not one object: plain tests compile it with no
# backend define, raylib tests with raylib, and sokol tests as
# Objective-C++ with sokol, and quietly picking one of those for everybody
# is the mixed-configuration ODR problem this is supposed to remove.
SOKOL_IMPL_OBJ := $(IMPL)/sokol_impl.o
FILES_PLAIN_OBJ := $(IMPL)/files-plain.o
FILES_RAYLIB_OBJ := $(IMPL)/files-raylib.o
FILES_SOKOL_OBJ := $(IMPL)/files-sokol.o
SETTINGS_OBJ := $(IMPL)/settings-raylib.o
YYJSON_OBJ := $(IMPL)/yyjson.o

define AH_TEST_COMPILE
	@mkdir -p $(dir $@)
	$(AH_COMPILE) -- $(CXX) $(CXXFLAGS_T) $(DEPFLAGS) -MF $@.d $(INCLUDES_T) -c $< -o $@
endef

# Implementation TUs never get a PCH: they define the sentinels that say they
# were compiled, or SOKOL_IMPL. --shared locks and renames, so a parallel
# make and a catalog leaf cannot read half an object.
define AH_IMPL_COMPILE
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --no-pch --shared --depends Makefile -- $(1) -c $< -o $@
endef

ALL_TESTS := \
	prompt_bar_test \
	subtree_rotation_test \
	window_events_test \
	text_input_no_host_enum_test \
	scroll_logical_anchor_test \
	flex_shrink_test \
	reorder_drag_test \
	draw_context_scale_test \
	focus_return_test \
	border_width_test \
	ui_glow_test \
	border_only_test \
	checkbox_mark_test \
	touch_target_test \
	touch_target_single_test \
	font_tier_scaling_test \
	text_scale_test \
	text_visibility_test \
	image_tint_test \
	icon_row_test \
	e2e_arguments_test \
	scrollbar_render_test \
	scroll_input_gate_test \
	middle_click_test \
	wheel_input_test \
	click_count_test \
	wheel_delta_kind_test \
	command_picker_test \
	command_picker_ui_test \
	terminal_test \
	terminal_commands_test \
	three_d_commands_test \
	state_commands_test \
	terminal_ui_test \
	font_atlas_measure_test \
	font_prewarm_test \
	sokol_letter_spacing_test \
	font_display_size_test \
	font_points_test \
	window_focus_test \
	glyph_placeholder_test \
	monospace_cell_test \
	font_memory_test \
	font_unload_test \
	font_unload_manager_test \
	ui_texture_lifecycle_test \
	ui_update_lifecycle_test \
	ui_update_lifecycle_single_test \
	drag_preview_test \
	drag_scroll_hit_test \
	parent_gesture_test \
	label_clip_test \
	label_test \
	tooltip_truncated_test \
	batched_text_overflow_test \
	scroll_clip_decoration_test \
	animation_test \
	sprite_animation_test \
	reveal_test \
	motion_config_test \
	reduced_motion_test \
	gesture_availability_test \
	appearance_test \
	frame_loop_test \
	headless_cadence_test \
	headless_time_test \
	file_drop_test \
	timer_test \
	jobs_test \
	frame_phases_test \
	color_value_test \
	value_types_test \
	value_types_none_test \
	color_palette_test \
	color_palette_none_test \
	wrappers_test \
	window_state_test \
	cursor_mode_test \
	animation_presets_test \
	shimmer_test \
	particles_test \
	trigger_volume_test \
	ui_modifiers_test \
	rotation_hit_test \
	ancestor_transform_test \
	text_units_test \
	utf8_sanitize_test \
	text_fit_test \
	none_measure_test \
	triangle_winding_none_test \
	text_unit_motion_test \
	text_alignment_test \
	text_origin_test \
	sound_volume_test \
	caption_test \
	audio_plugin_test \
	spatial_voice_test \
	audio_stream_test \
	music_stream_wrappers_test \
	synth_beep_test \
	json_test \
	mcp_server_test \
	settings_save_test \
	settings_comment_test \
	storage_codec_test \
	settings_path_test \
	settings_table_test \
	files_test_roots_test \
	files_e2e_temp_roots_test \
	files_e2e_tmpdir_env_test \
	clipboard_test \
	native_dialogs_test \
	native_dialogs_async_test \
	input_binding_codec_test \
	input_prompts_test \
	input_device_activity_test \
	input_activity_snapshot_test \
	input_chord_specificity_test \
	input_enum_actions_test \
	mouse_injection_parity_test \
	mouse_press_edge_test \
	input_repeat_test \
	multi_click_test \
	input_remap_test \
	input_axis_edge_test \
	input_overlay_test \
	file_watcher_test \
	render_capture_test \
	presented_frame_test \
	resize_render_target_test \
	triangle_winding_test \
	bug_note_test \
	charts_test \
	chart_options_test \
	system_profile_test \
	allocation_counters_test \
	system_groups_test \
	plugin_context_test \
	profiling_test \
	profiling_disabled_test \
	profiling_collapsed_test \
	spike_capture_test \
	render_counters_test \
	render_counters_disabled_test \
	perf_provider_warn_test \
	blend_mode_test \
	blur_shader_test \
	shader_fallback_test \
	e2e_shader_commands_test \
	rect_test \
	math3d_test \
	low_level_draw_test \
	vao_test \
	drawing_helpers_3d_test \
	rounded_corners_test \
	rounded_outline_mask_test \
	viewport_test \
	coord_conversion_test \
	grid_test \
	pathfinding_provider_test \
	bitset_test \
	log_file_test \
	crash_handler_test \
	default_logger_test \
	logging_stubs_test \
	logging_stubs_replace_test \
	core_include_shim_test \
	core_include_plugin_test \
	crash_handler_reentry_test \
	crash_handler_web_sim_test \
	crash_report_file_test \
	setting_row_style_test \
	icon_sizing_test \
	settings_presets_test \
	singleton_iteration_test \
	get_unique_test \
	singleton_add_test \
	ui_idle_cost_test \
	mk_cost_test \
	cached_singleton_test \
	press_delay_test \
	graphics_key_injection_test \
	e2e_gamepad_test \
	e2e_key_command_test \
	e2e_type_command_test \
	overlay_layer_test \
	popup_overlay_layer_test \
	unhandled_command_test \
	e2e_retry_test \
	e2e_running_command_test \
	e2e_resize_steps_test \
	e2e_render_checkpoint_test \
	e2e_window_size_test \
	e2e_app_test \
	e2e_audio_commands_test \
	e2e_audio_volume_test \
	e2e_audio_volume_disabled_test \
	e2e_register_command_test \
	e2e_screenshot_test \
	e2e_expect_screenshot_test \
	e2e_is_running_test \
	e2e_defer_unknown_test \
	e2e_pending_list_test \
	e2e_unread_press_test \
	e2e_right_hold_test \
	e2e_script_info_test \
	e2e_results_test \
	e2e_script_headers_test \
	point_in_element_test \
	e2e_ui_gestures_test \
	e2e_name_lookup_test \
	mouse_axis_action_test \
	card_and_type_scale_test \
	fixed_timestep_test \
	time_scale_substeps_test \
	audio_lifecycle_test \
	audio_stub_build_test \
	notimplemented_log_test \
	local_time_test \
	font_catalog_test \
	frame_rate_stats_test \
	tunable_test \
	byte_cache_test \
model_library_test \
lighting_zones_test \
	app_states_test \
	intro_sequence_test \
	graphics_concepts_pedantic_test \
	fixed_tick_rate_test \
	sound_playback_test \
	headless_runconfig_test \
	window_state_runconfig_test \
	harness_spellings_test \
	fit_content_test \
	label_inset_test \
	text_memo_test \
	pseudo_locale_test \
	editing_capability_test \
	autolayout_test \
	origin_rounding_test \
	trailing_anchor_test \
	dialog_test \
	escape_owner_test \
	modal_centering_test \
	dump_ui_test \
	accessibility_test \
	scroll_anchor_test \
	scroll_absolute_content_test \
	measure_config_test \
	widget_retirement_test \
	scroll_to_test \
	text_line_edit_test \
	grapheme_edit_test \
	entity_mapping_test \
	collection_binding_test \
	files_atomic_write_test \
	files_file_group_test \
	files_confined_path_test \
	files_resource_path_test \
	files_cache_path_test \
	files_documents_test \
	capture_test \
	capture_perf_test \
	capture_async_test \
	polyline_test \
	measure_memo_test \
	design_defaults_test \
	default_theme_test \
	entity_index_test \
	component_generation_test \
	index_scaling_test \
	query_seed_test \
	query_skip_mods_test \
	capture_attribution_test \
	capture_frame_boundary_test \
	draw_commands_test \
	raw_draw_test \
	collision_queries_test \
	effect_uniforms_test \
	texture_raii_test \
	cpu_image_test \
	mesh3d_test \
	audio_engine_test \
	graphics_window_test \
	files_misc_test \
	screen_luma_test \
	color_contrast_test \
	contrast_validation_test \
	auto_text_color_test \
	scissor_coalescing_test \
	blend_batch_test \
	draw_coalesce_test \
	focus_origin_test \
	tab_order_test \
	reset_focus_test \
	focus_select_on_focus_test \
	focus_fallback_test \
	focus_shortcuts_test \
	focus_cache_test \
	cleanup_order_test \
	attachment_test \
	canonical_snapshot_test \
	event_phases_test \
	draw_only_test \
	entity_pool_test \
	level_scope_test \
	upstream_plugins_test \
	session_reset_test \
	entity_query_test \
	entity_membership_test \
	temp_warning_caller_test \
	query_scratch_test \
	prefabs_test \
	get_or_default_test \
	component_toggle_test \
	query_extreme_by_test \
	query_filters_test \
	typed_entity_handle_test \
	input_injector_mouse_delta_test \
	keymap_test \
	label_clear_test \
	hit_priority_test \
	pointer_owner_test \
	two_trees_test \
	text_selection_test \
	selectable_text_test \
	word_policy_test \
	text_stroke_test \
	text_stroke_render_test \
	text_effects_test \
	text_effects_pixel_test \
	multiline_text_test \
	curved_text_test \
	subtree_hover_test \
	hover_focus_name_test \
	inert_test \
	menu_test \
	color_swatch_test \
	overlay_placement_test \
	tooltip_test \
	delayed_busy_test \
	progress_bar_test \
	psx_budget_test \
	psx_backend_test \
	pagination_test \
	random_engine_test \
	math_noise_helpers_test \
	render_order_test \
	draw_over_test \
	imm_draw_order_test \
	scroll_smoothing_test \
	scrollbar_gutter_test \
	setup_test \
	slot_at_creation_test \
	size_constraints_test \
	theme_scope_test \
	defer_test \
	draw_sort_test \
	gradient_line_test \
	gradient_line_pixel_test \
	config_size_test \
	config_strings_test \
	overdraw_audit_test \
	virtual_list_test \
	folded_range_test \
	text_action_names_test \
	sizing_repro_test \
	slider_test \
	rating_test \
	form_binding_test \
	split_test \
	downstream_gaps_test \
	headless_fallback_test \
	raylib_fallback_test \
	models_test \
	scene_lights_test \
	effects_uniform_cache_test \
	house_of_cards_test \
	frustum_test \
	eye_position_test \
	instance_batcher_test \
	instance_batcher_persist_test \
	lod_test \
	blob_shadow_test \
	world_label_test \
	impostor_atlas_test \
	render_view_test \
	image_test \
	image_raylib_test \
	texture_usable_test \
	texture_usable_raylib_test \
	texture_rgba_io_test \
	per_draw_filter_test \
	stepper_test \
	bg_inset_test \
	styling_test \
	system_tags_test \
	should_run_overload_test \
	system_deactivate_hook_test \
	library_duplicate_test \
	library_intern_test \
	incremental_loader_test \
	shared_handlers_test \
	default_font_test \
	load_font_size_test \
	glyph_packing_test \
	edit_keys_test \
	raw_text_edit_test \
	tab_container_test \
	segmented_control_test \
	tab_toggle_geometry_test \
	small_components_test \
	text_area_test \
	text_area_wrap_cache_test \
	text_input_test \
	text_input_on_submit_test \
	toast_test \
	text_wrap_test \
	inline_objects_test \
	label_word_wrap_test \
	styled_ellipsis_test \
	theme_io_test \
	tree_view_test \
	window_helpers_test \
	disclosure_test \
	alert_test \
	skeletal_test \
	translation_test \
	layout_inspector_test \
	letter_spacing_zero_test \
	imm_instance_test \
	padding_empty_test \
	mouse_pre_event_test

# .app packaging is macOS-only, and the test shells out to plutil.
ifeq ($(UNAME_S),Darwin)
ALL_TESTS += bundle_test
ALL_TESTS += native_dialogs_macos_test
ALL_TESTS += render_capture_metal_test
ALL_TESTS += triangle_winding_metal_test
ALL_TESTS += image_metal_test
ALL_TESTS += texture_usable_metal_test
# Sokol is Metal here, so macOS-only; renders headless, no window.
ALL_TESTS += sokol_blend_test
ALL_TESTS += sokol_capture_test
ALL_TESTS += sokol_text_effects_pixel_test
ALL_TESTS += sokol_geometry_test
ALL_TESTS += sokol_raw_draw_test
ALL_TESTS += sokol_effect_uniforms_test
ALL_TESTS += sokol_shader_fallback_test
ALL_TESTS += sokol_texture_raii_test
ALL_TESTS += sokol_cpu_image_test
ALL_TESTS += sokol_mesh3d_test
ALL_TESTS += sokol_audio_engine_test
ALL_TESTS += sokol_graphics_window_test
ALL_TESTS += sokol_files_misc_test
ALL_TESTS += sokol_math3d_test
ALL_TESTS += sokol_low_level_draw_test
ALL_TESTS += sokol_vao_test
ALL_TESTS += sokol_rounded_outline_mask_test
# Own process: the Metal backend cannot be re-initialised, so this cannot be a
# section of sokol_blend_test.
ALL_TESTS += sokol_hidpi_test
ALL_TESTS += capture_supersample_test
ALL_TESTS += sokol_resize_test
ALL_TESTS += sokol_multires_capture_test
ALL_TESTS += sokol_headless_run_test
ALL_TESTS += web_metal_symbols_test
ALL_TESTS += sokol_lazy_gl_test
ALL_TESTS += sokol_include_order_test
ALL_TESTS += sokol_wrappers_test
ALL_TESTS += sokol_frame_dt_test
ALL_TESTS += sokol_msaa_test
ALL_TESTS += sokol_cmd_chords_test
ALL_TESTS += sokol_mouse_pre_init_test
ALL_TESTS += sokol_startup_order_test
ALL_TESTS += staging_texture_leak_test
endif

RAYLIB_TESTS := \
	text_input_no_host_enum_test \
	auto_text_color_test \
	e2e_app_test \
	skeletal_test \
	math3d_test \
	drawing_helpers_3d_test \
	value_types_test \
	wrappers_test \
	window_focus_test \
	window_state_test \
	cursor_mode_test \
	click_count_test \
	edit_keys_test \
	raw_text_edit_test \
	default_logger_test \
	default_font_test \
	font_display_size_test \
	load_font_size_test \
	glyph_packing_test \
	prompt_bar_test \
	subtree_rotation_test \
	font_unload_manager_test \
	border_width_test \
	ui_glow_test \
	border_only_test \
	gradient_line_pixel_test \
	text_visibility_test \
	image_tint_test \
	scroll_input_gate_test \
	middle_click_test \
	wheel_input_test \
	wheel_delta_kind_test \
	command_picker_ui_test \
	terminal_ui_test \
	text_stroke_render_test \
	text_effects_pixel_test \
	curved_text_test \
	input_device_activity_test \
	input_activity_snapshot_test \
	input_enum_actions_test \
	mouse_injection_parity_test \
	mouse_press_edge_test \
	input_axis_edge_test \
	input_overlay_test \
	render_capture_test \
	texture_rgba_io_test \
	presented_frame_test \
	resize_render_target_test \
	triangle_winding_test \
	bug_note_test \
	blur_shader_test \
	shader_fallback_test \
	rounded_outline_mask_test \
	clipboard_test \
	mk_cost_test \
	capture_perf_test \
	headless_fallback_test \
	raylib_fallback_test \
	models_test \
	scene_lights_test \
	effects_uniform_cache_test \
	house_of_cards_test \
	frustum_test \
	eye_position_test \
	instance_batcher_test \
	instance_batcher_persist_test \
	dialog_test \
	escape_owner_test \
	modal_centering_test \
	plugin_context_test \
	dump_ui_test \
	scroll_anchor_test \
	measure_config_test \
	scroll_anchor_test \
	widget_retirement_test \
	text_line_edit_test \
	grapheme_edit_test \
	delayed_busy_test \
	progress_bar_test \
	render_order_test \
	setup_test \
	size_constraints_test \
	slider_test \
	form_binding_test \
	split_test \
	stepper_test \
	styling_test \
	tab_container_test \
	segmented_control_test \
	small_components_test \
	text_area_test \
	text_input_test \
	text_input_on_submit_test \
	focus_select_on_focus_test \
	color_swatch_test \
	editing_capability_test \
	label_inset_test \
	fit_content_test \
	headless_runconfig_test \
	headless_time_test \
	window_state_runconfig_test \
	harness_spellings_test \
	fixed_timestep_test \
	time_scale_substeps_test \
	audio_lifecycle_test \
	sound_playback_test \
	card_and_type_scale_test \
	mouse_axis_action_test \
	unhandled_command_test \
	overlay_layer_test \
	popup_overlay_layer_test \
	press_delay_test \
	graphics_key_injection_test \
	e2e_gamepad_test \
	text_wrap_test \
	inline_objects_test \
	label_word_wrap_test \
	styled_ellipsis_test \
	theme_io_test \
	tree_view_test \
	disclosure_test \
	layout_inspector_test \
	raw_draw_test \
	collision_queries_test \
	effect_uniforms_test \
	texture_raii_test \
	cpu_image_test \
	mesh3d_test \
	audio_engine_test \
	graphics_window_test \
	files_misc_test \
	low_level_draw_test \
	vao_test

ifeq ($(UNAME_S),Darwin)
ALL_TESTS += gesture_availability_macos_test
endif

TEST_BINS := $(addprefix $(OUT)/,$(ALL_TESTS))

# Declared after ALL_TESTS so the bare-name aliases are actually included.
.PHONY: all test clean $(ALL_TESTS)

all: $(TEST_BINS)

# Bare names stay usable: `make split_test` builds $(OUT)/split_test.
$(ALL_TESTS): %: $(OUT)/%

# One rule for every test. The raylib split rides on target-specific variables
# rather than a second copy of the recipe.
RAYLIB_BINS := $(addprefix $(OUT)/,$(RAYLIB_TESTS))

CXXFLAGS_T = $(CXXFLAGS)
INCLUDES_T = $(INCLUDES)
LDFLAGS_T  =

$(RAYLIB_BINS): CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(RAYLIB_BINS): INCLUDES_T = $(INCLUDES_RAYLIB)
$(RAYLIB_BINS): LDFLAGS_T  = $(LDFLAGS_RAYLIB)

$(OUT)/crash_handler_web_sim_test: CXXFLAGS_T = $(CXXFLAGS) -D__EMSCRIPTEN__
$(OUT)/crash_handler_web_sim_test: INCLUDES_T = -Iweb_sim $(INCLUDES)

# Shift+Enter is a raw is_key_down check, and the key injector is only wired in
# behind this macro. Without it the backend is asked directly and answers false
# with no window, so the modifier half of a chord cannot be tested at all.
$(OUT)/input_device_activity_test $(OUT)/input_enum_actions_test $(OUT)/input_axis_edge_test $(OUT)/input_overlay_test $(OUT)/mouse_press_edge_test: LDFLAGS_T = $(subst $(RAYLIB_LIB)/libraylib.a,-L$(RAYLIB_LIB) -lraylib,$(LDFLAGS_RAYLIB))
# These tests double every raylib input function they exercise and stub
# the rest (input_raylib_unused_stubs.h), so they link no raylib at all.
# Linking the real archive pulls rcore.c.o for the unused window/rlgl entry
# points, and raylib 6.x's rcore.c.o also defines the doubled input
# functions: duplicate symbols against a static-only install. Keep just the
# platform frameworks (either raylib spelling is stripped, so this holds on
# Linux too).
$(OUT)/input_device_activity_test $(OUT)/input_enum_actions_test $(OUT)/input_axis_edge_test $(OUT)/input_overlay_test $(OUT)/mouse_press_edge_test: LDFLAGS_T = $(subst -lraylib,,$(subst $(RAYLIB_LIB)/libraylib.a,,$(LDFLAGS_RAYLIB)))

$(OUT)/text_input_no_host_enum_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/text_area_test $(OUT)/scroll_input_gate_test $(OUT)/middle_click_test $(OUT)/edit_keys_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/raw_text_edit_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/text_area_test $(OUT)/scroll_input_gate_test $(OUT)/wheel_input_test $(OUT)/edit_keys_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/text_area_test $(OUT)/scroll_input_gate_test $(OUT)/edit_keys_test $(OUT)/graphics_key_injection_test $(OUT)/input_activity_snapshot_test $(OUT)/e2e_gamepad_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/text_area_test $(OUT)/scroll_input_gate_test $(OUT)/wheel_input_test $(OUT)/wheel_delta_kind_test $(OUT)/edit_keys_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/text_area_test $(OUT)/scroll_input_gate_test $(OUT)/edit_keys_test $(OUT)/graphics_key_injection_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/text_area_test $(OUT)/scroll_input_gate_test $(OUT)/edit_keys_test $(OUT)/graphics_key_injection_test $(OUT)/input_activity_snapshot_test $(OUT)/e2e_gamepad_test $(OUT)/form_binding_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/e2e_right_hold_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_ENABLE_E2E_TESTING=
$(OUT)/e2e_script_info_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_ENABLE_E2E_TESTING=

# Target-specific flags propagate from a binary to its object, which is what
# lets the matrix below stay stated once, on the binary. Shared objects are
# the exception and spell their own flags out.
# Objects are the point, not intermediates make may delete after linking.
.SECONDARY:

$(OBJ)/%.o: %.cpp
	$(AH_TEST_COMPILE)

# Filter to objects: depfiles and the explicit header prerequisites below
# list headers, and a bare $^ would hand them all to the linker.
$(OUT)/%: $(OBJ)/%.o
	$(CXX) $(filter %.o,$^) $(LDFLAGS_T) -o $@

$(YYJSON_OBJ): ../vendor/yyjson/yyjson.c ../vendor/yyjson/yyjson.h
	$(call AH_IMPL_COMPILE,$(CC) -std=c99 -Wall -Wextra -g $(DEPFLAGS) -MF $@.d)

$(FILES_PLAIN_OBJ): ../src/plugins/files.cpp
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS) $(DEPFLAGS) -MF $@.d $(INCLUDES))

$(FILES_RAYLIB_OBJ): ../src/plugins/files.cpp
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS_RAYLIB) $(DEPFLAGS) -MF $@.d $(INCLUDES_RAYLIB))

$(FILES_SOKOL_OBJ): ../src/plugins/files.cpp
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL= -x objective-c++ $(DEPFLAGS) -MF $@.d $(INCLUDES))

$(SETTINGS_OBJ): ../src/plugins/settings.cpp
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS_RAYLIB) $(DEPFLAGS) -MF $@.d $(INCLUDES_RAYLIB))

$(IMPL)/file_watcher.o: ../src/plugins/file_watcher.cpp
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS) $(DEPFLAGS) -MF $@.d $(INCLUDES))

$(IMPL)/native_dialogs.o: ../src/plugins/native_dialogs.cpp
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS) $(DEPFLAGS) -MF $@.d $(INCLUDES))

$(IMPL)/native_dialogs_macos.o: ../src/plugins/native_dialogs_macos.mm
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS) $(DEPFLAGS) -MF $@.d $(INCLUDES))

# The canonical sokol TU is the web example's rather than a second copy, and
# it must be Objective-C++ for Metal.
$(SOKOL_IMPL_OBJ): ../examples/web/sokol_impl.cc
	$(call AH_IMPL_COMPILE,$(CXX) $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL= -x objective-c++ $(DEPFLAGS) -MF $@.d $(INCLUDES))

$(IMPL)/entity_mapping_test_helper.o: ../examples/entity_mapping_test_helper.cpp
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --shared --depends Makefile -- $(CXX) $(CXXFLAGS) $(DEPFLAGS) -MF $@.d $(INCLUDES) -I../examples -c $< -o $@

# Exceptions. A rule with prerequisites and no recipe adds to the pattern
# rules above instead of replacing them. The single-collection tests need
# no exception any more: their in-source define is what makes ah_compile.py
# compile them plain, in their own configuration.
$(OUT)/entity_mapping_test: $(IMPL)/entity_mapping_test_helper.o
$(OUT)/entity_mapping_test: INCLUDES_T += -I../examples
$(OUT)/random_engine_test:  CXXFLAGS_T += -DAFTER_HOURS_ENABLE_RANDOM
$(OUT)/temp_warning_caller_test: CXXFLAGS_T += -DAFTER_HOURS_DEBUG
$(OUT)/graphics_concepts_pedantic_test: CXXFLAGS_T += -Wpedantic -Werror
$(OUT)/graphics_concepts_pedantic_test: INCLUDES_T = -I$(INCLUDE_ROOT) -isystem $(AFTERHOURS_ROOT)/vendor -isystem $(BREW_PREFIX)/include
$(OUT)/sound_volume_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/sound_volume_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/caption_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/caption_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/audio_plugin_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/audio_plugin_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/spatial_voice_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/spatial_voice_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/audio_stream_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/audio_stream_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/json_test: $(YYJSON_OBJ)
$(OUT)/mcp_server_test: $(YYJSON_OBJ)
$(OUT)/settings_comment_test: $(YYJSON_OBJ)
$(OUT)/settings_table_test: $(YYJSON_OBJ)
$(OUT)/plugin_context_test: $(FILES_RAYLIB_OBJ) $(SETTINGS_OBJ) $(YYJSON_OBJ)
$(OUT)/files_atomic_write_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_file_group_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_confined_path_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_resource_path_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_test_roots_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_e2e_temp_roots_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_e2e_tmpdir_env_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_cache_path_test: $(FILES_PLAIN_OBJ)
$(OUT)/files_documents_test: $(FILES_PLAIN_OBJ)
$(OUT)/bundle_test: $(FILES_PLAIN_OBJ)
$(OUT)/file_watcher_test: $(IMPL)/file_watcher.o

$(OUT)/native_dialogs_async_test: $(IMPL)/native_dialogs.o

$(OBJ)/native_dialogs_macos_test.o: native_dialogs_macos_test.mm
	$(AH_TEST_COMPILE)
$(OUT)/native_dialogs_macos_test: $(IMPL)/native_dialogs_macos.o
$(OUT)/native_dialogs_macos_test: LDFLAGS_T = -framework Cocoa

ifeq ($(UNAME_S),Darwin)
$(OUT)/reduced_motion_test: LDFLAGS_T += -framework AppKit
$(OUT)/appearance_test: LDFLAGS_T += -framework AppKit
endif

ifeq ($(UNAME_S),Darwin)
$(OBJ)/gesture_availability_macos_test.o: gesture_availability_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/gesture_availability_macos_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_ENABLE_MACOS_GESTURES -fblocks
$(OUT)/gesture_availability_macos_test: LDFLAGS_T = -framework AppKit
endif

# Sokol's implementation TU must be Objective-C++ for Metal; reuse the web
# example's rather than keeping a second copy.
SOKOL_FRAMEWORKS := -framework Metal -framework MetalKit -framework Cocoa \
                    -framework QuartzCore -framework AudioToolbox -framework Foundation
$(OUT)/sokol_blend_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_blend_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_blend_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_capture_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_capture_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_capture_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/sokol_capture_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_geometry_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_geometry_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_geometry_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
# Two probe objects and the audit they prove, rather than one recipe that
# compiles three files and tracks none of them. The probes get no PCH: one
# is a web simulation and the other is its native control.
$(OBJ)/web_probe_web.o: web_sim/web_probe.cpp web_sim/emscripten.h
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --no-pch -- $(CXX) $(CXXFLAGS) $(DEPFLAGS) -MF $@.d -DAFTER_HOURS_USE_SOKOL= -DSOKOL_GLES3=1 -D__EMSCRIPTEN__ -isystem $(CURDIR)/web_sim $(INCLUDES) -c $< -o $@
$(OBJ)/web_probe_native.o: web_sim/web_probe.cpp
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --no-pch -- $(CXX) $(CXXFLAGS) $(DEPFLAGS) -MF $@.d -DAFTER_HOURS_USE_SOKOL= -DSOKOL_METAL=1 $(INCLUDES) -c $< -o $@
$(OUT)/web_metal_symbols.audit: $(OBJ)/web_probe_web.o $(OBJ)/web_probe_native.o
	@if nm -u $(OBJ)/web_probe_web.o | grep -E '_?(metal|vulkan)_'; then echo "web probe references Metal/Vulkan symbols (R-144 regression)"; exit 1; fi
	@if ! nm -u $(OBJ)/web_probe_native.o | grep -q '_metal_create_system_device'; then echo "native control lost Metal symbols (over-exclusion)"; exit 1; fi
	@echo "web: no undefined metal_*/vulkan_* symbols" > $@
	@echo "native: metal_* symbols referenced" >> $@
$(OUT)/web_metal_symbols_test: $(OUT)/web_metal_symbols.audit
$(OUT)/web_metal_symbols_test: CXXFLAGS_T += -DWEB_METAL_AUDIT_PATH=\"$(OUT)/web_metal_symbols.audit\"

# These explicit header prerequisites date from one-command compiles whose
# .d covered only sokol_impl.cc. Per-object depfiles cover them now; the
# lines stay because they also say what each test is about.
$(OUT)/sokol_blend_test: ../src/backends/sokol/drawing_helpers.h
$(OUT)/sokol_capture_test: ../src/backends/sokol/drawing_helpers.h ../src/capture.h ../src/graphics_common.h
$(OUT)/sokol_text_effects_pixel_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_text_effects_pixel_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++ -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/sokol_text_effects_pixel_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_text_effects_pixel_test: ../src/plugins/ui/text_effects.h ../src/plugins/ui/rendering.h text_effects_pixel_cases.h
$(OUT)/text_effects_pixel_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/sokol_geometry_test: ../src/backends/sokol/drawing_helpers.h
$(OUT)/sokol_raw_draw_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_raw_draw_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++ -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/sokol_raw_draw_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_raw_draw_test: ../src/backends/sokol/drawing_helpers.h ../src/drawing_helpers.h
$(OUT)/sokol_effect_uniforms_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_effect_uniforms_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_effect_uniforms_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_effect_uniforms_test: ../src/plugins/effects.h ../src/backends/sokol/backend.h
$(OUT)/sokol_shader_fallback_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_shader_fallback_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_shader_fallback_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_shader_fallback_test: ../src/graphics.h ../src/shader_failures.h ../src/plugins/effects.h ../src/plugins/e2e_testing/shader_commands.h ../src/backends/sokol/backend.h
$(OUT)/sokol_texture_raii_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_texture_raii_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_texture_raii_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_texture_raii_test: ../src/backends/sokol/drawing_helpers.h ../src/drawing_helpers.h
$(OUT)/sokol_cpu_image_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_cpu_image_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_cpu_image_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_cpu_image_test: ../src/image.h ../src/backends/sokol/drawing_helpers.h
$(OUT)/sokol_mesh3d_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_mesh3d_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_mesh3d_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_mesh3d_test: ../src/drawing_helpers_3d.h ../src/backends/sokol/drawing_helpers_3d.h
$(OUT)/sokol_audio_engine_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_audio_engine_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_audio_engine_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_audio_engine_test: ../src/plugins/audio_helpers.h
$(OUT)/sokol_graphics_window_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_graphics_window_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_graphics_window_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_graphics_window_test: ../src/graphics.h ../src/backends/sokol/backend.h
$(OUT)/sokol_files_misc_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_files_misc_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_files_misc_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_files_misc_test: ../src/compression.h ../src/plugins/font_atlas.h
$(OUT)/sokol_math3d_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_math3d_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_math3d_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_math3d_test: ../src/plugins/math3d.h
$(OUT)/sokol_low_level_draw_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_low_level_draw_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_low_level_draw_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_low_level_draw_test: ../src/low_level_draw.h ../src/backends/sokol/drawing_helpers.h
$(OUT)/sokol_vao_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_vao_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_vao_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_vao_test: ../src/low_level_draw.h ../src/backends/sokol/drawing_helpers.h
$(OUT)/sokol_rounded_outline_mask_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_rounded_outline_mask_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_rounded_outline_mask_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_rounded_outline_mask_test: ../src/backends/sokol/drawing_helpers.h ../src/plugins/ui/rounded_corners.h
$(OUT)/sokol_hidpi_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_hidpi_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_hidpi_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/capture_supersample_test: $(SOKOL_IMPL_OBJ)
$(OUT)/capture_supersample_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/capture_supersample_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/capture_supersample_test: ../src/backends/sokol/drawing_helpers.h ../src/backends/sokol/backend.h
$(OUT)/sokol_resize_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_resize_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_resize_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_resize_test: ../src/backends/sokol/backend.h ../src/backends/sokol/window_macos.h ../src/backends/sokol/capture_impl.h
$(OUT)/sokol_multires_capture_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_multires_capture_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_multires_capture_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_headless_run_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_headless_run_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_headless_run_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_lazy_gl_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_lazy_gl_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_lazy_gl_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_lazy_gl_test: ../src/backends/sokol/drawing_helpers.h ../src/backends/sokol/backend.h
$(OUT)/sokol_include_order_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_include_order_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_include_order_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_wrappers_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_wrappers_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_wrappers_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/sokol_wrappers_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_wrappers_test: ../src/backends/sokol/drawing_helpers.h ../src/backends/sokol/backend.h
$(OUT)/sokol_frame_dt_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_frame_dt_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_frame_dt_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_frame_dt_test: ../src/backends/sokol/backend.h
$(OUT)/sokol_msaa_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_msaa_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_msaa_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_msaa_test: ../src/backends/sokol/drawing_helpers.h ../src/backends/sokol/backend.h
$(OUT)/sokol_cmd_chords_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_cmd_chords_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_cmd_chords_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_cmd_chords_test: ../src/backends/sokol/backend.h
$(OUT)/sokol_startup_order_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_startup_order_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_startup_order_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_startup_order_test: ../src/backends/sokol/backend.h ../src/backends/sokol/capture_impl.h

$(OUT)/staging_texture_leak_test: $(SOKOL_IMPL_OBJ)
$(OUT)/staging_texture_leak_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/staging_texture_leak_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/staging_texture_leak_test: ../src/backends/sokol/capture_impl.h

$(OBJ)/render_capture_metal_test.o: render_capture_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/render_capture_metal_test: $(SOKOL_IMPL_OBJ)
$(OUT)/render_capture_metal_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/render_capture_metal_test: LDFLAGS_T = $(SOKOL_FRAMEWORKS)

$(OBJ)/triangle_winding_metal_test.o: triangle_winding_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/triangle_winding_metal_test: $(SOKOL_IMPL_OBJ)
$(OUT)/triangle_winding_metal_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/triangle_winding_metal_test: LDFLAGS_T = $(SOKOL_FRAMEWORKS)

$(OBJ)/image_metal_test.o: image_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/image_metal_test: $(SOKOL_IMPL_OBJ)
$(OUT)/image_metal_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/image_metal_test: LDFLAGS_T = $(SOKOL_FRAMEWORKS)

$(OUT)/blur_shader_test: $(FILES_RAYLIB_OBJ)
$(OUT)/effect_uniforms_test: $(FILES_RAYLIB_OBJ)
$(OUT)/shader_fallback_test: $(FILES_RAYLIB_OBJ)
$(OUT)/sokol_shader_fallback_test: $(FILES_SOKOL_OBJ)
$(OUT)/texture_raii_test: $(FILES_RAYLIB_OBJ)
$(OUT)/texture_rgba_io_test: $(FILES_RAYLIB_OBJ)
$(OUT)/drawing_helpers_3d_test: $(FILES_RAYLIB_OBJ)
$(OUT)/low_level_draw_test: $(FILES_RAYLIB_OBJ)
$(OUT)/vao_test: $(FILES_RAYLIB_OBJ)
$(OUT)/sokol_vao_test: $(FILES_SOKOL_OBJ)
$(OUT)/sokol_low_level_draw_test: $(FILES_SOKOL_OBJ)
$(OUT)/cpu_image_test: $(FILES_RAYLIB_OBJ)
$(OUT)/mesh3d_test: $(FILES_RAYLIB_OBJ)
$(OUT)/audio_engine_test: $(FILES_RAYLIB_OBJ)
$(OUT)/graphics_window_test: $(FILES_RAYLIB_OBJ)
$(OUT)/files_misc_test: $(FILES_RAYLIB_OBJ)
$(OUT)/sokol_files_misc_test: $(FILES_SOKOL_OBJ)
$(OUT)/sokol_graphics_window_test: $(FILES_SOKOL_OBJ)
$(OUT)/sokol_audio_engine_test: $(FILES_SOKOL_OBJ)
$(OUT)/sokol_mesh3d_test: $(FILES_SOKOL_OBJ)
$(OUT)/sokol_cpu_image_test: $(FILES_SOKOL_OBJ)
$(OUT)/sokol_texture_raii_test: $(FILES_SOKOL_OBJ)
$(OUT)/sokol_effect_uniforms_test: $(FILES_SOKOL_OBJ)

$(OBJ)/image_raylib_test.o: image_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/image_raylib_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/image_raylib_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/image_raylib_test: LDFLAGS_T = $(LDFLAGS_RAYLIB)

$(OBJ)/logging_stubs_replace_test.o: logging_stubs_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/logging_stubs_replace_test: CXXFLAGS_T += -DLOGGING_STUBS_REPLACE

$(OBJ)/texture_usable_metal_test.o: texture_usable_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/texture_usable_metal_test: $(SOKOL_IMPL_OBJ)
$(OUT)/texture_usable_metal_test: CXXFLAGS_T = $(CXXFLAGS) -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/texture_usable_metal_test: LDFLAGS_T = $(SOKOL_FRAMEWORKS)

$(OBJ)/texture_usable_raylib_test.o: texture_usable_test.cpp
	$(AH_TEST_COMPILE)
$(OUT)/texture_usable_raylib_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/texture_usable_raylib_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/texture_usable_raylib_test: LDFLAGS_T = $(LDFLAGS_RAYLIB)

$(OUT)/per_draw_filter_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB)
$(OUT)/per_draw_filter_test: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/per_draw_filter_test: LDFLAGS_T = $(LDFLAGS_RAYLIB)

# Windows/Vulkan cross-build (from macOS, via zig). The .exes link on the Mac
# and run on the Windows box. They render headless and read pixels back, so
# they can't run until the headless device + capture land (Phases 3-4);
# in this phase linking is the check. Not part of `all`.
# Objects and one shared sokol implementation object, with depfiles, so a
# header edit rebuilds what it should. No PCH: a cross PCH through zig c++
# is not exercised, and sixteen files is not the edit loop.
WIN_VULKAN_OUT := $(OUT)/win
WIN_VULKAN_TESTS := sokol_blend_test sokol_geometry_test sokol_raw_draw_test sokol_effect_uniforms_test sokol_texture_raii_test sokol_cpu_image_test sokol_mesh3d_test sokol_audio_engine_test sokol_graphics_window_test sokol_files_misc_test sokol_math3d_test sokol_low_level_draw_test sokol_vao_test sokol_hidpi_test \
	sokol_resize_test sokol_include_order_test
WIN_VULKAN_BINS := $(addprefix $(WIN_VULKAN_OUT)/,$(addsuffix .exe,$(WIN_VULKAN_TESTS))) \
	$(WIN_VULKAN_OUT)/render_capture_vulkan_test.exe
WIN_VULKAN_CXXFLAGS := -std=c++20 -Wall -Wextra -g -target x86_64-windows-gnu \
	-DAFTER_HOURS_USE_VULKAN
WIN_VULKAN_INCLUDES := $(INCLUDES) -isystem $(AFTERHOURS_ROOT)/vendor/vulkan/include
WIN_VULKAN_LDFLAGS := -lvulkan-1 -lkernel32 -luser32 -lshell32 -lgdi32

$(WIN_VULKAN_OUT)/libvulkan-1.a: $(AFTERHOURS_ROOT)/vendor/vulkan/vulkan-1.def
	@mkdir -p $(WIN_VULKAN_OUT)
	zig dlltool -d $< -l $@ -m i386:x86-64

WIN_VULKAN_OBJ := $(WIN_VULKAN_OUT)/obj
define AH_WIN_COMPILE
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --no-pch -- zig c++ $(WIN_VULKAN_CXXFLAGS) $(DEPFLAGS) -MF $@.d $(WIN_VULKAN_INCLUDES) -c $< -o $@
endef
$(WIN_VULKAN_OBJ)/%.o: %.cpp
	$(AH_WIN_COMPILE)
$(WIN_VULKAN_OBJ)/render_capture_vulkan_test.o: render_capture_test.cpp
	$(AH_WIN_COMPILE)
$(WIN_VULKAN_OBJ)/sokol_impl.o: ../examples/web/sokol_impl.cc
	@mkdir -p $(dir $@)
	$(AH_COMPILE) --no-pch --shared --depends Makefile -- zig c++ $(WIN_VULKAN_CXXFLAGS) $(DEPFLAGS) -MF $@.d $(WIN_VULKAN_INCLUDES) -c $< -o $@
$(WIN_VULKAN_OUT)/%.exe: $(WIN_VULKAN_OBJ)/%.o $(WIN_VULKAN_OBJ)/sokol_impl.o $(WIN_VULKAN_OUT)/libvulkan-1.a
	zig c++ $(WIN_VULKAN_CXXFLAGS) $(filter %.o,$^) -L$(WIN_VULKAN_OUT) $(WIN_VULKAN_LDFLAGS) -o $@

win-vulkan: $(WIN_VULKAN_BINS)
.PHONY: win-vulkan

# The runner runs every selected test even when one fails, then reports. The
# loop before it dropped each exit code, so only the last test's status
# escaped and a red suite read green.
check-boundaries:
	sh check_test_hygiene.sh
	bash ../check_plugin_boundaries.sh
	sh ui_boundary_check.sh
	sh theme_bypass_check.sh
.PHONY: check-boundaries

# Shards, affected selection and the runner. The matrix above stays the only
# list: tools/ah_tests.py reads make -n and ah_compile.py's decision for each
# real compile, groups by backend and configuration, and selects from the
# per-object .d graph, shared implementation objects included. Every test is
# its own process, sokol tests never overlap, and backend variants of one
# source never overlap either. Missing depfiles select everything;
# test-deps bootstraps the graph with the preprocessor when asked.
JOBS ?= 4
BASE ?= HEAD
SHARD ?=
AH_TESTS := $(PYTHON3) $(AFTERHOURS_ROOT)/tools/ah_tests.py \
    --make-arg RAYLIB_PREFIX=$(RAYLIB_PREFIX) \
    --make-arg BREW_PREFIX=$(BREW_PREFIX)

.PHONY: test-shards test-shard build-shard test-deps affected test-affected
test-shards:
	$(AH_TESTS) shards

test-deps:
	$(AH_TESTS) deps --jobs $(JOBS)

affected:
	$(AH_TESTS) affected --base $(BASE)

build-shard:
	$(AH_TESTS) build --shard "$(SHARD)" --jobs $(JOBS)

# No check-boundaries here: a shard is one CI job of several, and the
# boundaries are their own step rather than twelve copies of one.
test-shard:
	$(AH_TESTS) run --shard "$(SHARD)" --build --jobs $(JOBS)

test-affected: check-boundaries
	$(AH_TESTS) run --base $(BASE) --build --jobs $(JOBS)

# `all` still builds in this make, so make -j owns the build and JOBS owns
# how many test processes run at once.
test: check-boundaries all
	$(AH_TESTS) run --jobs $(JOBS)

clean:
	rm -rf $(TEST_BINS) $(addsuffix .d,$(TEST_BINS)) $(addsuffix .dSYM,$(TEST_BINS))
	rm -rf $(OBJ) $(IMPL) $(OUT)/web_metal_symbols.audit
	rm -f input_system_mouse_delta_backend_smoke.o smoke_raylib.o smoke_sokol.o
	rm -rf $(INCLUDE_ROOT)
	rm -rf $(WIN_VULKAN_OUT)

# Per-object depfiles, plus the old per-binary ones a stale output directory
# may still hold. PCH depfiles are not included: ah_compile.py checks the
# PCH against its own depfile before every compile that uses it, and the
# object depfile lists the headers either way.
-include $(wildcard $(OBJ)/*.d) $(wildcard $(IMPL)/*.d) $(wildcard $(WIN_VULKAN_OUT)/obj/*.d) $(wildcard $(OUT)/*.d)

$(OBJ)/profiling_benchmark_on.o: profiling_benchmark.cpp
	$(AH_TEST_COMPILE)
$(OUT)/profiling_benchmark_on: CXXFLAGS_T = $(CXXFLAGS) -O2 -DAFTERHOURS_ENABLE_PROFILING=1

$(OBJ)/profiling_benchmark_off.o: profiling_benchmark.cpp
	$(AH_TEST_COMPILE)
$(OUT)/profiling_benchmark_off: CXXFLAGS_T = $(CXXFLAGS) -O2 -DAFTERHOURS_ENABLE_PROFILING=0

.PHONY: profiling-benchmark
profiling-benchmark: $(OUT)/profiling_benchmark_on $(OUT)/profiling_benchmark_off
	$(OUT)/profiling_benchmark_off stopped
	$(OUT)/profiling_benchmark_on stopped
	$(OUT)/profiling_benchmark_on record
	$(OUT)/profiling_benchmark_on panel

$(OBJ)/profiling_render_benchmark_on.o: profiling_benchmark.cpp
	$(AH_TEST_COMPILE)
$(OUT)/profiling_render_benchmark_on: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -O2 -DAFTERHOURS_ENABLE_PROFILING=1
$(OUT)/profiling_render_benchmark_on: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/profiling_render_benchmark_on: LDFLAGS_T = $(LDFLAGS_RAYLIB)

$(OBJ)/profiling_render_benchmark_off.o: profiling_benchmark.cpp
	$(AH_TEST_COMPILE)
$(OUT)/profiling_render_benchmark_off: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -O2 -DAFTERHOURS_ENABLE_PROFILING=0
$(OUT)/profiling_render_benchmark_off: INCLUDES_T = $(INCLUDES_RAYLIB)
$(OUT)/profiling_render_benchmark_off: LDFLAGS_T = $(LDFLAGS_RAYLIB)

.PHONY: profiling-render-benchmark
profiling-render-benchmark: $(OUT)/profiling_render_benchmark_on $(OUT)/profiling_render_benchmark_off
	$(OUT)/profiling_render_benchmark_off stopped 3000 "$(PROFILING_FONT)"
	$(OUT)/profiling_render_benchmark_on stopped 3000 "$(PROFILING_FONT)"
	$(OUT)/profiling_render_benchmark_on record 3000 "$(PROFILING_FONT)"
	$(OUT)/profiling_render_benchmark_on panel 3000 "$(PROFILING_FONT)"

$(OUT)/font_atlas_measure_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/font_prewarm_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/sokol_letter_spacing_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/font_points_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/glyph_placeholder_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/glyph_packing_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/load_font_size_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/font_display_size_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/font_memory_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/font_unload_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/font_unload_manager_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/headless_fallback_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/capture_perf_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
$(OUT)/raylib_fallback_test: CXXFLAGS_T += -DAFTERHOURS_TEST_FIXTURES=\"$(CURDIR)/fixtures\"
# Shares the examples' Kenney tree rather than checking in a second copy.
$(OUT)/models_test: CXXFLAGS_T += -DAFTERHOURS_MODEL_FIXTURE=\"$(realpath ../examples/catalog/3d/tree-large.glb)\"
$(OUT)/house_of_cards_test: CXXFLAGS_T += -DAFTERHOURS_MODELS_DIR=\"$(realpath ../examples/catalog/3d)\"
$(OUT)/instance_batcher_test: CXXFLAGS_T += -DAFTERHOURS_MODELS_DIR=\"$(realpath ../examples/catalog/3d)\"
$(OUT)/instance_batcher_persist_test: CXXFLAGS_T += -DAFTERHOURS_MODELS_DIR=\"$(realpath ../examples/catalog/3d)\"

$(OUT)/sokol_mouse_pre_init_test: $(SOKOL_IMPL_OBJ)
$(OUT)/sokol_mouse_pre_init_test: CXXFLAGS_T += -DAFTER_HOURS_USE_SOKOL= -x objective-c++
$(OUT)/sokol_mouse_pre_init_test: LDFLAGS_T += $(SOKOL_FRAMEWORKS)
$(OUT)/sokol_mouse_pre_init_test: ../src/backends/sokol/backend.h

$(OUT)/mouse_injection_parity_test: CXXFLAGS_T = $(CXXFLAGS_RAYLIB) -DAFTER_HOURS_ENABLE_E2E_TESTING=
