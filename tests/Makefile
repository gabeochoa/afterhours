# Makefile for afterhours automated tests
#
# Usage:
#   make        - Build all tests
#   make test   - Build and run all tests
#   make win-vulkan - Cross-build sokol tests for Windows/Vulkan -> output/win/*.exe
#   make clean  - Remove test binaries

CXX := clang++
CXXFLAGS := -std=c++20 -Wall -Wextra -g
CXXFLAGS_RAYLIB := $(CXXFLAGS) -DAFTER_HOURS_USE_RAYLIB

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
INCLUDE_ROOT := $(CURDIR)/.afh-include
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
	input_repeat_test \
	multi_click_test \
	input_remap_test \
	input_axis_edge_test \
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
	math3d_test \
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
	cleanup_order_test \
	attachment_test \
	canonical_snapshot_test \
	event_phases_test \
	draw_only_test \
	entity_pool_test \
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
	config_size_test \
	config_strings_test \
	overdraw_audit_test \
	virtual_list_test \
	folded_range_test \
	text_action_names_test \
	sizing_repro_test \
	slider_test \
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
	water_surface_test \
