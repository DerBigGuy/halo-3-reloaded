// Native PC HaloScript function definition descriptors and hs_function_table (replaces hs.spec).
#if !defined(_XBOX) || defined(__clang__)

#include <stddef.h>
#include "hs/hs_function.h"
#include "hs/hs_function_definition.h"
#include "hs/hs_types.h"

template<int k_parameter_count>
struct s_hs_function_definition_storage
{
    short return_type;
    unsigned short flags;
    hs_evaluate_function_definition evaluate;
    void *parse;
    short formal_parameter_count;
    short formal_parameters[k_parameter_count];
};

typedef char hs_fn_storage_return_check[(offsetof(s_hs_function_definition_storage<1>, return_type) == offsetof(hs_function_definition, return_type)) ? 1 : -1];
typedef char hs_fn_storage_flags_check[(offsetof(s_hs_function_definition_storage<1>, flags) == offsetof(hs_function_definition, flags)) ? 1 : -1];
typedef char hs_fn_storage_evaluate_check[(offsetof(s_hs_function_definition_storage<1>, evaluate) == offsetof(hs_function_definition, evaluate)) ? 1 : -1];
typedef char hs_fn_storage_parse_check[(offsetof(s_hs_function_definition_storage<1>, parse) == offsetof(hs_function_definition, parse)) ? 1 : -1];
typedef char hs_fn_storage_count_check[(offsetof(s_hs_function_definition_storage<1>, formal_parameter_count) == offsetof(hs_function_definition, formal_parameter_count)) ? 1 : -1];
typedef char hs_fn_storage_params1_check[(offsetof(s_hs_function_definition_storage<1>, formal_parameters) == offsetof(hs_function_definition, formal_parameters)) ? 1 : -1];
typedef char hs_fn_storage_params10_check[(offsetof(s_hs_function_definition_storage<10>, formal_parameters) == offsetof(hs_function_definition, formal_parameters)) ? 1 : -1];
typedef char hs_fn_storage_size1_check[(sizeof(s_hs_function_definition_storage<1>) == sizeof(hs_function_definition)) ? 1 : -1];

extern "C" {
void ai_any_player_needs_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void ai_globals_set_scripted_time_evaluate(short function_index, long thread_index, bool initialize);
void ai_has_player_in_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void ai_migrate_evaluate(short function_index, long thread_index, bool initialize);
void ai_play_line_at_point_evaluate(short function_index, long thread_index, bool initialize);
void ai_play_line_at_point_variant_evaluate(short function_index, long thread_index, bool initialize);
void ai_play_line_evaluate(short function_index, long thread_index, bool initialize);
void ai_player_needs_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_attach_units_evaluate_hs(short function_index, long thread_index, bool initialize);
void ai_scripting_detach_unit_list_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_force_active_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_encounter_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_encounter_salience_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_objective_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_scripted_target_evaluate(short function_index, long thread_index, bool initialize);
void ai_set_avoidance_disabled_evaluate(short function_index, long thread_index, bool initialize);
void ai_set_erase_time_evaluate(short function_index, long thread_index, bool initialize);
void ai_task_deaths_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_count_evaluate(short function_index, long thread_index, bool initialize);
void bink_play_by_index_evaluate(short function_index, long thread_index, bool initialize);
void bink_play_credits_evaluate(short function_index, long thread_index, bool initialize);
void bink_play_credits_skippable_evaluate(short function_index, long thread_index, bool initialize);
void bink_play_index_raw_evaluate(short function_index, long thread_index, bool initialize);
void bink_stop_evaluate(short function_index, long thread_index, bool initialize);
void biped_set_flag13_evaluate(short function_index, long thread_index, bool initialize);
void campaign_metagame_grant_profile_achievement_evaluate(short function_index, long thread_index, bool initialize);
void campaign_metagame_set_enabled_evaluate(short function_index, long thread_index, bool initialize);
void chud_add_scripted_navpoint_evaluate(short function_index, long thread_index, bool initialize);
void chud_cinematic_start_evaluate(short function_index, long thread_index, bool initialize);
void chud_dispose_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void chud_get_cutscene_flag_evaluate(short function_index, long thread_index, bool initialize);
void chud_remove_scripted_navpoint_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_fire_grenades_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_spike_grenades_evaluate(short function_index, long thread_index, bool initialize);
void chud_set_navpoints_active_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_apply_item_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_get_early_exit_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_get_tag_field_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_lighting_clear_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_lighting_clear_object_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_lighting_rebuild_all_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_attach_lighting_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_create_from_scene_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_get_effect_scenery_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_start_animation_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_play_dialogue_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_reset_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_reset_object_groups_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_scene_object_create_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_scene_object_create_with_animation_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_scene_object_create_with_name_animation_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_scene_object_create_with_name_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_scene_object_hide_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_scene_start_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_screen_fade_out_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_start_effect_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_start_screen_effect_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_start_shot_sound_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_tag_reference_get_scene_music_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_tag_reference_test_scene_object_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_activity_disabled_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_custom_animation_object_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_custom_animation_player_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_face_enabled_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_move_to_destination_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_move_to_destination_flag_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_posture_flag_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_shoot_at_point_enabled_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_start_custom_animation_extra_at_point_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_start_custom_animation_extra_evaluate(short function_index, long thread_index, bool initialize);
void cutscene_title_show_evaluate(short function_index, long thread_index, bool initialize);
void director_setup_flying_camera_at_camera_point_evaluate(short function_index, long thread_index, bool initialize);
void effect_render_enable_evaluate(short function_index, long thread_index, bool initialize);
void effect_render_set_camera_relative_evaluate(short function_index, long thread_index, bool initialize);
void effect_render_set_first_person_hidden_evaluate(short function_index, long thread_index, bool initialize);
void effect_render_set_flag0_evaluate(short function_index, long thread_index, bool initialize);
void effect_render_set_flag2_evaluate(short function_index, long thread_index, bool initialize);
void first_person_weapon_clear_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void first_person_weapon_has_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void first_person_weapon_set_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void flock_create_evaluate(short function_index, long thread_index, bool initialize);
void font_cache_disable_evaluate(short function_index, long thread_index, bool initialize);
void game_campaign_metagame_enabled_evaluate(short function_index, long thread_index, bool initialize);
void game_clear_map_completed_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_queue_global_event_evaluate(short function_index, long thread_index, bool initialize);
void game_insertion_point_get_evaluate(short function_index, long thread_index, bool initialize);
void game_player_level_at_least_one_evaluate(short function_index, long thread_index, bool initialize);
void game_player_level_at_least_three_evaluate(short function_index, long thread_index, bool initialize);
void game_player_level_at_least_two_evaluate(short function_index, long thread_index, bool initialize);
void game_player_level_at_least_zero_evaluate(short function_index, long thread_index, bool initialize);
void game_pvs_test_cluster_evaluate(short function_index, long thread_index, bool initialize);
void game_set_coop_player_mapping_evaluate(short function_index, long thread_index, bool initialize);
void game_set_map_completed_evaluate(short function_index, long thread_index, bool initialize);
void game_teams_are_traitors_evaluate(short function_index, long thread_index, bool initialize);
void game_tuning_get_value_evaluate(short function_index, long thread_index, bool initialize);
void game_tuning_set_value_evaluate(short function_index, long thread_index, bool initialize);
void game_unlock_maps_after_won_evaluate(short function_index, long thread_index, bool initialize);
void giant_get_slider_value_evaluate(short function_index, long thread_index, bool initialize);
void hs_damage_objects_effect_evaluate(short function_index, long thread_index, bool initialize);
void hs_damage_objects_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_is_active_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_is_finished_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_if_needed_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_facing_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_lightmap_shadowless_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_teleport_to_point_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_create_by_name_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_destroy_by_name_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_predict_high_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_predict_low_evaluate(short function_index, long thread_index, bool initialize);
void main_activate_cinematic_zone_evaluate(short function_index, long thread_index, bool initialize);
void main_disable_cinematic_zone_evaluate(short function_index, long thread_index, bool initialize);
void main_enable_cinematic_zone_evaluate(short function_index, long thread_index, bool initialize);
void main_noop_evaluate(short function_index, long thread_index, bool initialize);
void main_save_core_evaluate(short function_index, long thread_index, bool initialize);
void main_save_core_name_evaluate(short function_index, long thread_index, bool initialize);
void main_set_active_zone_set_evaluate(short function_index, long thread_index, bool initialize);
void object_at_index_evaluate(short function_index, long thread_index, bool initialize);
void object_clamp_b4_short_evaluate(short function_index, long thread_index, bool initialize);
void object_list_count_excluding_dead_evaluate(short function_index, long thread_index, bool initialize);
void object_set_invalid_for_recycling_evaluate_hs(short function_index, long thread_index, bool initialize);
void object_set_lifetime_evaluate(short function_index, long thread_index, bool initialize);
void object_set_timeout_evaluate(short function_index, long thread_index, bool initialize);
void player0_set_pitch_evaluate_hs(short function_index, long thread_index, bool initialize);
void player1_set_pitch_evaluate(short function_index, long thread_index, bool initialize);
void player2_set_pitch_evaluate(short function_index, long thread_index, bool initialize);
void player3_set_pitch_evaluate(short function_index, long thread_index, bool initialize);
void player_control_clear_scripted_look_evaluate(short function_index, long thread_index, bool initialize);
void player_control_fade_in_evaluate(short function_index, long thread_index, bool initialize);
void player_control_fade_out_evaluate(short function_index, long thread_index, bool initialize);
void player_control_lock_gaze_evaluate(short function_index, long thread_index, bool initialize);
void player_control_set_fade_evaluate(short function_index, long thread_index, bool initialize);
void player_control_set_scripted_look_primary_evaluate(short function_index, long thread_index, bool initialize);
void player_control_set_scripted_look_secondary_evaluate(short function_index, long thread_index, bool initialize);
void player_control_unlock_gaze_evaluate(short function_index, long thread_index, bool initialize);
void player_get_invalid_index_evaluate(short function_index, long thread_index, bool initialize);
void player_input_get_flag_d8_evaluate(short function_index, long thread_index, bool initialize);
void player_input_inhibit_evaluate(short function_index, long thread_index, bool initialize);
void player_input_set_flag78_evaluate(short function_index, long thread_index, bool initialize);
void render_enable_camera_fx_evaluate(short function_index, long thread_index, bool initialize);
void render_get_state_evaluate(short function_index, long thread_index, bool initialize);
void render_set_exposure_evaluate(short function_index, long thread_index, bool initialize);
void render_set_exposure_full_evaluate(short function_index, long thread_index, bool initialize);
void render_set_exposure_scale_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_off_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_on_with_dynamic_lights_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_position_object_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_render_lights_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_aspect_ratio_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_field_of_view_degrees_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_field_of_view_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_position_offset_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_resolution_evaluate(short function_index, long thread_index, bool initialize);
void scenario_current_zone_set_get_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_at_frame_loop_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_animation_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_animation_relative_fraction_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_animation_relative_object_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_animation_relative_with_looping_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_animation_relative_with_speed_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_animation_with_speed_evaluate(short function_index, long thread_index, bool initialize);
void scripted_looping_sound_start_with_effect_evaluate(short function_index, long thread_index, bool initialize);
void scripted_music_stop_all(short function_index, long thread_index, bool initialize);
void scripted_sound_new_with_subtitle_evaluate(short function_index, long thread_index, bool initialize);
void sound_set_voice_gain_evaluate(short function_index, long thread_index, bool initialize);
void terminal_is_accessed_evaluate(short function_index, long thread_index, bool initialize);
void terminal_is_read_evaluate(short function_index, long thread_index, bool initialize);
void unit_dodge_evaluate(short function_index, long thread_index, bool initialize);
void unit_get_current_weapon_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_drop_support_weapon_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_immune_to_falling_damage_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_component_flag_8_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_spew_infection_evaluate(short function_index, long thread_index, bool initialize);
void unit_set_animation_speed_evaluate(short function_index, long thread_index, bool initialize);
void vehicle_has_player_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_activity_disabled_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_custom_animation_object_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_custom_animation_player_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_face_enabled_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_move_to_destination_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_move_to_destination_flag_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_posture_flag_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_shoot_at_point_enabled_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_start_custom_animation2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_start_custom_animation_extra_at_point_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_start_custom_animation_extra_evaluate(short function_index, long thread_index, bool initialize);
}

void ai_attach_cs_evaluate(short function_index, long thread_index, bool initialize);
void ai_enter_squad_vehicles_evaluate(short function_index, long thread_index, bool initialize);
void ai_fighting_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_globals_dialogue_enable_evaluate(short function_index, long thread_index, bool initialize);
void ai_globals_get_ai_active_evaluate(short function_index, long thread_index, bool initialize);
void ai_globals_grenades_enabled_evaluate(short function_index, long thread_index, bool initialize);
void ai_globals_set_ai_active_evaluate(short function_index, long thread_index, bool initialize);
void ai_magically_see_evaluate(short function_index, long thread_index, bool initialize);
void ai_magically_see_object_evaluate(short function_index, long thread_index, bool initialize);
void ai_play_line_at_player_evaluate(short function_index, long thread_index, bool initialize);
void ai_play_line_on_object_evaluate(short function_index, long thread_index, bool initialize);
void ai_play_line_on_object_for_team(short function_index, long thread_index, bool initialize);
void ai_player_get_vehicle_squad_evaluate(short function_index, long thread_index, bool initialize);
void ai_queue_cs_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_abort_activity_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_allegiance_break_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_allegiance_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_allegiance_remove_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_attach_unit_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_berserk_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_biped_morph_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_braindead_by_unit_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_braindead_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_bring_forward_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_cannot_die_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_combat_status_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_detach_unit_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_disposable_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_erase_all_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_erase_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_exit_vehicle2_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_exit_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_flock_definition_set_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_flock_delete(short function_index, long thread_index, bool initialize);
void ai_scripting_flock_delete_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_force_active_by_unit_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_get_squad_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_get_turret_ai_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_get_unit_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_ignore_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_in_vehicle_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_kill_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_kill_multiplayer_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_kill_silent_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_kill_silent_multiplayer_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_leadership_all_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_leadership_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_living_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_living_fraction_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_migrate_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_morph_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_nearest_point_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_nonswarm_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_pathfinding_generate_all_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_place2_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_place2_multiplayer_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_place_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_place_in_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_place_multiplayer_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_point_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_point_set_get_point_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_prefer_target_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_prefer_target_team_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_random_point_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_renew_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_resurrect_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_active_camo_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_activity_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_blind_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_deaf_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_task2_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_task_condition_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_task_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_team_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_set_weapon_up_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_squad_migrate_form_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_strength_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_suppress_combat_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_swarm_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_task_status_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_teleport_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_teleport_to_starting_location_if_outside_bsp_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_vitality_pinned_evaluate(short function_index, long thread_index, bool initialize);
void ai_scripting_wall_lean_evaluate(short function_index, long thread_index, bool initialize);
void ai_spawn_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_stack_cs_evaluate(short function_index, long thread_index, bool initialize);
void ai_task_count_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_enter2_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_enter_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_enter_immediate2_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_enter_immediate_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_flip_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_get_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_get_from_starting_location_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_overturned_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_reserve_evaluate(short function_index, long thread_index, bool initialize);
void ai_vehicle_reserve_seat_evaluate(short function_index, long thread_index, bool initialize);
void animation_manager_add_preferred_animation_evaluate(short function_index, long thread_index, bool initialize);
void bink_play_evaluate(short function_index, long thread_index, bool initialize);
void bink_playback_time_left_hs_ticks_evaluate(short function_index, long thread_index, bool initialize);
void biped_ragdoll_evaluate(short function_index, long thread_index, bool initialize);
void breakable_surfaces_enable_evaluate(short function_index, long thread_index, bool initialize);
void breakable_surfaces_reset_evaluate(short function_index, long thread_index, bool initialize);
void camera_render_main_camera_to_texture_camera_evaluate(short function_index, long thread_index, bool initialize);
void campaign_metagame_set_profile_bit_evaluate(short function_index, long thread_index, bool initialize);
void campaign_metagame_update_object_score_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_set_fade_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_crosshair_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_grenades_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_messages_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_motion_sensor_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_shield_evaluate(short function_index, long thread_index, bool initialize);
void chud_scripting_show_weapon_stats_evaluate(short function_index, long thread_index, bool initialize);
void chud_texture_cam_set_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_camera_set_easing_in_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_camera_set_easing_out_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_create_and_attach_players_weapon_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_destroy_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_move_attached_objects_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_create_from_cinematic_scene_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_destroy_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_get_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_get_scenery_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_object_get_unit_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_outro_start_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_scripting_suppress_bsp_object_creation_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_set_active_camera_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_set_early_exit_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_set_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_set_shot_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_set_title_delayed_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_set_title_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_show_letterbox_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_show_letterbox_immediate_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_skip_start_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_skip_stop_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_start_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_stop_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_tag_reference_get_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_tag_reference_get_dialogue_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_tag_reference_get_effect_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_tag_reference_get_music_evaluate(short function_index, long thread_index, bool initialize);
void cinematic_tag_reference_get_scene_evaluate(short function_index, long thread_index, bool initialize);
void closed_caption_enable_evaluate(short function_index, long thread_index, bool initialize);
void cs_abort_on_alert_thread_1_evaluate(short function_index, long thread_index, bool initialize);
void cs_abort_on_combat_status_thread_1_evaluate(short function_index, long thread_index, bool initialize);
void cs_abort_on_damage_thread_1_evaluate(short function_index, long thread_index, bool initialize);
void cs_command_script_queued_evaluate(short function_index, long thread_index, bool initialize);
void cs_command_script_running_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_abort_on_alert2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_abort_on_combat_status2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_abort_on_damage2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_abort_on_vehicle_exit2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_action_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_aim_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_aim_object_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_aim_player_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_approach_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_approach_player_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_approach_stop_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_boost_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_crouch2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_crouch_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_deploy_turret_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_die_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_draw_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_enable_dialogue_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_enable_looking_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_enable_moving_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_enable_pathfinding_failsafe_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_enable_targeting_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_face_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_face_object_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_face_player_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_fly_by2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_fly_by_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_fly_to2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_fly_to_and_face2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_fly_to_and_face_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_fly_to_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_force_combat_status_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_by2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_by_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_to2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_to_and_face_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_to_and_posture_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_to_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_to_nearest_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_to_vehicle2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_go_to_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_grenade_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_ignore_obstacles_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_jump_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_jump_to_point_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_look_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_look_object_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_look_player_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_melee_direction_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_move_in_direction_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_movement_mode_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_moving_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_pause_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_play_line_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_play_sound2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_play_sound3_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_play_sound_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_player_melee_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_posture_exit_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_posture_set_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_set_pathfinding_radius_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_set_style_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_shoot_at_point_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_shoot_at_target2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_shoot_at_target_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_smash_direction_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_start_custom_animation2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_start_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_start_looping_custom_animation2_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_start_looping_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_stop_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_stop_sound_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_stow_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_suppress_dialogue_global_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_swarm_from_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_swarm_to_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_teleport_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_turn_sharpness_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_vehicle_speed_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_vehicle_speed_instantaneous_evaluate(short function_index, long thread_index, bool initialize);
void cs_cs_vocalize_evaluate(short function_index, long thread_index, bool initialize);
void cs_number_queued_evaluate(short function_index, long thread_index, bool initialize);
void cs_running_atom_action_evaluate(short function_index, long thread_index, bool initialize);
void cs_running_atom_dialogue_evaluate(short function_index, long thread_index, bool initialize);
void cs_running_atom_evaluate(short function_index, long thread_index, bool initialize);
void cs_running_atom_movement_evaluate(short function_index, long thread_index, bool initialize);
void device_animate_overlay_evaluate(short function_index, long thread_index, bool initialize);
void device_animate_position_evaluate(short function_index, long thread_index, bool initialize);
void device_closes_automatically_set_evaluate(short function_index, long thread_index, bool initialize);
void device_get_position_evaluate(short function_index, long thread_index, bool initialize);
void device_get_power_evaluate(short function_index, long thread_index, bool initialize);
void device_group_change_only_once_more_set_evaluate(short function_index, long thread_index, bool initialize);
void device_group_get_value_evaluate(short function_index, long thread_index, bool initialize);
void device_group_set_actual_value_evaluate(short function_index, long thread_index, bool initialize);
void device_group_set_desired_value_evaluate(short function_index, long thread_index, bool initialize);
void device_ignore_player_set_evaluate(short function_index, long thread_index, bool initialize);
void device_one_sided_set_evaluate(short function_index, long thread_index, bool initialize);
void device_operates_automatically_set_evaluate(short function_index, long thread_index, bool initialize);
void device_set_actual_position_evaluate(short function_index, long thread_index, bool initialize);
void device_set_desired_position_evaluate(short function_index, long thread_index, bool initialize);
void device_set_never_appears_locked_evaluate(short function_index, long thread_index, bool initialize);
void device_set_overlay_track_evaluate(short function_index, long thread_index, bool initialize);
void device_set_position_track_evaluate(short function_index, long thread_index, bool initialize);
void device_set_power_evaluate(short function_index, long thread_index, bool initialize);
void director_get_camera_third_person_evaluate(short function_index, long thread_index, bool initialize);
void director_script_camera_evaluate(short function_index, long thread_index, bool initialize);
void director_set_camera_third_person_evaluate(short function_index, long thread_index, bool initialize);
void director_setup_flying_camera_at_scenario_point_evaluate(short function_index, long thread_index, bool initialize);
void disable_character_ground_adhesion_forces_evaluate(short function_index, long thread_index, bool initialize);
void flock_start_evaluate(short function_index, long thread_index, bool initialize);
void flock_stop_evaluate(short function_index, long thread_index, bool initialize);
void game_all_quiet_evaluate(short function_index, long thread_index, bool initialize);
void game_can_use_flashlights_set_evaluate(short function_index, long thread_index, bool initialize);
void game_coop_player_count_evaluate(short function_index, long thread_index, bool initialize);
void game_difficulty_level_get_evaluate(short function_index, long thread_index, bool initialize);
void game_difficulty_level_get_ignore_easy_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_active_player_count_by_team_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_ai_scripting_allegiance_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_game_won_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_garbage_collect_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_get_game_object_list_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_give_object_ownership_to_team_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_in_round_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_mp_team_allegiance_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_players_by_team_evaluate(short function_index, long thread_index, bool initialize);
void game_engine_respawn_override_timers_evaluate(short function_index, long thread_index, bool initialize);
void game_is_cooperative_evaluate(short function_index, long thread_index, bool initialize);
void game_is_playtest_evaluate(short function_index, long thread_index, bool initialize);
void game_lost_evaluate(short function_index, long thread_index, bool initialize);
void game_pvs_scripted_clear_evaluate(short function_index, long thread_index, bool initialize);
void game_pvs_scripted_set_camera_point_evaluate(short function_index, long thread_index, bool initialize);
void game_pvs_scripted_set_object_evaluate(short function_index, long thread_index, bool initialize);
void game_safe_to_save_evaluate(short function_index, long thread_index, bool initialize);
void game_safe_to_speak_evaluate(short function_index, long thread_index, bool initialize);
void game_save_cancel_evaluate(short function_index, long thread_index, bool initialize);
void game_save_cinematic_skip_evaluate(short function_index, long thread_index, bool initialize);
void game_save_immediate_evaluate(short function_index, long thread_index, bool initialize);
void game_save_no_timeout_evaluate(short function_index, long thread_index, bool initialize);
void game_save_safe_evaluate(short function_index, long thread_index, bool initialize);
void game_saving_evaluate(short function_index, long thread_index, bool initialize);
void game_state_reverted_evaluate(short function_index, long thread_index, bool initialize);
void game_time_get_evaluate(short function_index, long thread_index, bool initialize);
void game_time_set_rate_scale_evaluate(short function_index, long thread_index, bool initialize);
void game_won_evaluate(short function_index, long thread_index, bool initialize);
void garbage_collect_now_evaluate(short function_index, long thread_index, bool initialize);
void garbage_collect_unsafe_evaluate(short function_index, long thread_index, bool initialize);
void global_physics_velocity_frame_set_evaluate(short function_index, long thread_index, bool initialize);
void hs_damage_new_evaluate(short function_index, long thread_index, bool initialize);
void hs_damage_object_effect_list_evaluate(short function_index, long thread_index, bool initialize);
void hs_damage_object_list_evaluate(short function_index, long thread_index, bool initialize);
void hs_damage_players_evaluate(short function_index, long thread_index, bool initialize);
void hs_director_set_camera_mode_evaluate(short function_index, long thread_index, bool initialize);
void hs_disable_cinematic_lightmap_shadow_evaluate(short function_index, long thread_index, bool initialize);
void hs_effect_new_at_ai_point_evaluate(short function_index, long thread_index, bool initialize);
void hs_effect_new_evaluate(short function_index, long thread_index, bool initialize);
void hs_effect_new_from_object_marker_evaluate(short function_index, long thread_index, bool initialize);
void hs_effect_new_on_ground_evaluate(short function_index, long thread_index, bool initialize);
void hs_effect_new_random_evaluate(short function_index, long thread_index, bool initialize);
void hs_enable_cinematic_lightmap_shadow_evaluate(short function_index, long thread_index, bool initialize);
void hs_enable_debug_globals_evaluate(short function_index, long thread_index, bool initialize);
void hs_enable_debug_scripting_evaluate(short function_index, long thread_index, bool initialize);
void hs_evaluate_arithmetic(short function_index, long thread_index, bool initialize);
void hs_evaluate_begin(short function_index, long thread_index, bool initialize);
void hs_evaluate_begin_random(short function_index, long thread_index, bool initialize);
void hs_evaluate_equality(short function_index, long thread_index, bool initialize);
void hs_evaluate_if(short function_index, long thread_index, bool initialize);
void hs_evaluate_inequality(short function_index, long thread_index, bool initialize);
void hs_evaluate_inspect(short function_index, long thread_index, bool initialize);
void hs_evaluate_logical(short function_index, long thread_index, bool initialize);
void hs_evaluate_object_cast_up(short function_index, long thread_index, bool initialize);
void hs_evaluate_set(short function_index, long thread_index, bool initialize);
void hs_evaluate_sleep(short function_index, long thread_index, bool initialize);
void hs_evaluate_sleep_forever(short function_index, long thread_index, bool initialize);
void hs_evaluate_sleep_until(short function_index, long thread_index, bool initialize);
void hs_evaluate_wake(short function_index, long thread_index, bool initialize);
void hs_interpolator_evaluate_at_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_evaluate_at_time_delta_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_evaluate_at_time_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_evaluate_at_time_fraction_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_flip_last_interpolator_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_get_current_phase_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_get_current_time_fraction_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_get_current_value_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_get_final_time_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_get_final_value_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_get_start_time_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_get_start_value_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_restart_all_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_restart_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_set_current_value_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_start_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_start_smooth_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_stop_all_evaluate(short function_index, long thread_index, bool initialize);
void hs_interpolator_stop_evaluate(short function_index, long thread_index, bool initialize);
void hs_not_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_anew_containing_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_anew_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_anew_multiplayer_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_clone_containing_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_clone_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_clone_multiplayer_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_containing_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_create_multiplayer_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_destroy_all_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_destroy_all_type_mask_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_destroy_containing_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_destroy_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_hide_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_list_get_element_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_permutation_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_region_state_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_shadowless_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_shield_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_shield_stun_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_set_shield_stun_infinite_evaluate(short function_index, long thread_index, bool initialize);
void hs_object_teleport_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_can_see_flag_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_can_see_object_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_delete_by_definition_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_distance_to_flag_evaluate(short function_index, long thread_index, bool initialize);
void hs_objects_distance_to_object_evaluate(short function_index, long thread_index, bool initialize);
void hs_pin_evaluate(short function_index, long thread_index, bool initialize);
void hs_players_evaluate(short function_index, long thread_index, bool initialize);
void hs_print_evaluate(short function_index, long thread_index, bool initialize);
void hs_random_range_evaluate(short function_index, long thread_index, bool initialize);
void hs_real_random_range_evaluate(short function_index, long thread_index, bool initialize);
void hs_reset_scripts(short function_index, long thread_index, bool initialize);
void hs_script_finished_evaluate(short function_index, long thread_index, bool initialize);
void hs_script_started(short function_index, long thread_index, bool initialize);
void hs_scripting_get_executing_thread_index_evaluate(short function_index, long thread_index, bool initialize);
void hs_scripting_kill_all_threads_evaluate(short function_index, long thread_index, bool initialize);
void hs_scripting_kill_running_thread_evaluate(short function_index, long thread_index, bool initialize);
void hs_subtitle_evaluate(short function_index, long thread_index, bool initialize);
void hs_teleport_players_not_in_trigger_volume_evaluate(short function_index, long thread_index, bool initialize);
void hs_trigger_volume_test_objects_all_evaluate(short function_index, long thread_index, bool initialize);
void hs_trigger_volume_test_objects_any_evaluate(short function_index, long thread_index, bool initialize);
void input_feedback_suppress_evaluate(short function_index, long thread_index, bool initialize);
void lights_enable_evaluate(short function_index, long thread_index, bool initialize);
void main_activate_designer_zone_evaluate(short function_index, long thread_index, bool initialize);
void main_deactivate_designer_zone_evaluate(short function_index, long thread_index, bool initialize);
void main_load_core_evaluate(short function_index, long thread_index, bool initialize);
void main_load_core_name_evaluate(short function_index, long thread_index, bool initialize);
void main_reset_map_evaluate(short function_index, long thread_index, bool initialize);
void main_revert_map_scripting_evaluate(short function_index, long thread_index, bool initialize);
void main_switch_bsp_evaluate(short function_index, long thread_index, bool initialize);
void main_switch_zone_set_evaluate(short function_index, long thread_index, bool initialize);
void mover_scripting_set_program_evaluate(short function_index, long thread_index, bool initialize);
void object_at_marker_evaluate(short function_index, long thread_index, bool initialize);
void object_can_take_damage_evaluate(short function_index, long thread_index, bool initialize);
void object_cannot_take_damage_evaluate(short function_index, long thread_index, bool initialize);
void object_cinematic_collision_evaluate(short function_index, long thread_index, bool initialize);
void object_cinematic_lod_evaluate(short function_index, long thread_index, bool initialize);
void object_cinematic_visibility_evaluate(short function_index, long thread_index, bool initialize);
void object_damage_damage_section_evaluate(short function_index, long thread_index, bool initialize);
void object_get_ai_evaluate(short function_index, long thread_index, bool initialize);
void object_list_children_by_definition_evaluate(short function_index, long thread_index, bool initialize);
void object_list_count_evaluate(short function_index, long thread_index, bool initialize);
void object_list_count_not_dead_evaluate(short function_index, long thread_index, bool initialize);
void object_list_from_ai_reference_evaluate(short function_index, long thread_index, bool initialize);
void object_model_target_destroyed_evaluate(short function_index, long thread_index, bool initialize);
void object_model_targets_destroyed_evaluate(short function_index, long thread_index, bool initialize);
void object_recycling_system_add_volume_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_cannot_die_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_clear_all_function_variables_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_clear_function_variable_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_dynamic_simulation_disable_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_get_health_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_get_parent_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_get_shield_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_set_deleted_when_deactivated_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_set_function_variable_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_set_phantom_power_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_set_physics_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_set_shield_effect_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_set_velocity2_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_set_velocity_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_vitality_pinned_evaluate(short function_index, long thread_index, bool initialize);
void object_scripting_wake_physics_evaluate(short function_index, long thread_index, bool initialize);
void object_set_always_active_evaluate(short function_index, long thread_index, bool initialize);
void object_set_custom_animations_hold_on_last_frame_evaluate(short function_index, long thread_index, bool initialize);
void object_set_custom_animations_prevent_lipsync_head_movement_evaluate(short function_index, long thread_index, bool initialize);
void object_set_melee_attack_inhibited_evaluate(short function_index, long thread_index, bool initialize);
void object_set_ranged_attack_inhibited_evaluate(short function_index, long thread_index, bool initialize);
void objects_enable_warthog_chaingun_light_evaluate(short function_index, long thread_index, bool initialize);
void objects_scripting_attach_evaluate(short function_index, long thread_index, bool initialize);
void objects_scripting_detach_evaluate(short function_index, long thread_index, bool initialize);
void objects_scripting_set_scale_evaluate(short function_index, long thread_index, bool initialize);
void observer_block_for_one_frame_evaluate(short function_index, long thread_index, bool initialize);
void overlapped_task_toggle_debug_rendering_evaluate(short function_index, long thread_index, bool initialize);
void physics_constants_reset_evaluate(short function_index, long thread_index, bool initialize);
void physics_constants_set_gravity_halo_relative_evaluate(short function_index, long thread_index, bool initialize);
void player0_controller_get_look_invert_evaluate(short function_index, long thread_index, bool initialize);
void player0_controller_set_look_invert_evaluate(short function_index, long thread_index, bool initialize);
void player0_looking_down_evaluate(short function_index, long thread_index, bool initialize);
void player0_looking_up_evaluate(short function_index, long thread_index, bool initialize);
void player_active_camouflage_on_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_accept_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_action_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_back_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_cancel_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_cinematic_skip_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_grenade_trigger_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_jump_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_look_relative_all_directions_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_look_relative_down_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_look_relative_left_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_look_relative_right_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_look_relative_up_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_lookstick_backward_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_lookstick_forward_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_melee_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_move_relative_all_directions_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_primary_trigger_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_reset_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_rotate_grenades_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_rotate_weapons_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_start_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_vision_trigger_evaluate(short function_index, long thread_index, bool initialize);
void player_control_action_test_zoom_evaluate(short function_index, long thread_index, bool initialize);
void player_control_unzoom_all_evaluate(short function_index, long thread_index, bool initialize);
void player_flashlight_on_evaluate(short function_index, long thread_index, bool initialize);
void player_input_enable_evaluate(short function_index, long thread_index, bool initialize);
void player_input_mostly_inhibit_evaluate(short function_index, long thread_index, bool initialize);
void player_training_activate_crouch_evaluate(short function_index, long thread_index, bool initialize);
void player_training_activate_flashlight_evaluate(short function_index, long thread_index, bool initialize);
void player_training_activate_jump_evaluate(short function_index, long thread_index, bool initialize);
void player_training_activate_stealth_evaluate(short function_index, long thread_index, bool initialize);
void player_training_enable_scripted_evaluate(short function_index, long thread_index, bool initialize);
void player_training_set_scripted_training_text_evaluate(short function_index, long thread_index, bool initialize);
void player_training_show_scripted_training_text_evaluate(short function_index, long thread_index, bool initialize);
void predict_bink_movie_evaluate(short function_index, long thread_index, bool initialize);
void recorded_animation_get_time_left_for_scripting_evaluate(short function_index, long thread_index, bool initialize);
void recorded_animation_kill_evaluate(short function_index, long thread_index, bool initialize);
void recorded_animation_play_and_delete_evaluate(short function_index, long thread_index, bool initialize);
void recorded_animation_play_and_hover_evaluate(short function_index, long thread_index, bool initialize);
void recorded_animation_play_evaluate(short function_index, long thread_index, bool initialize);
void render_animate_depth_of_field_blur_evaluate(short function_index, long thread_index, bool initialize);
void render_animate_depth_of_field_evaluate(short function_index, long thread_index, bool initialize);
void render_animate_exposure_evaluate(short function_index, long thread_index, bool initialize);
void render_autoexposure_instant_evaluate(short function_index, long thread_index, bool initialize);
void render_enable_depth_of_field_evaluate(short function_index, long thread_index, bool initialize);
void render_postprocess_reset_color_tweaking_evaluate(short function_index, long thread_index, bool initialize);
void render_set_depth_of_field_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_on_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_render_mode_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_object_marker_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_position_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_set_target_evaluate(short function_index, long thread_index, bool initialize);
void render_texture_camera_target_object_evaluate(short function_index, long thread_index, bool initialize);
void runtime_platform_on_target_platform_evaluate(short function_index, long thread_index, bool initialize);
void saved_film_set_playback_game_speed_evaluate(short function_index, long thread_index, bool initialize);
void scenario_active_zone_is_tag_available_evaluate(short function_index, long thread_index, bool initialize);
void scenario_kill_trigger_volume_disable_evaluate(short function_index, long thread_index, bool initialize);
void scenario_kill_trigger_volume_enable_evaluate(short function_index, long thread_index, bool initialize);
void scenario_soft_ceiling_enable_evaluate(short function_index, long thread_index, bool initialize);
void scenario_trigger_volume_return_objects_by_type_evaluate(short function_index, long thread_index, bool initialize);
void scenario_trigger_volume_return_objects_evaluate(short function_index, long thread_index, bool initialize);
void scenario_trigger_volume_test_object_evaluate(short function_index, long thread_index, bool initialize);
void scenario_trigger_volume_test_players_all_evaluate(short function_index, long thread_index, bool initialize);
void scenario_trigger_volume_test_players_evaluate(short function_index, long thread_index, bool initialize);
void scenario_zone_set_index_get_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_get_ticks_remaining_for_scripting_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_at_frame_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_idle_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_loop_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_relative_at_frame_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_relative_evaluate(short function_index, long thread_index, bool initialize);
void scenery_animation_start_relative_loop_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_pan_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_absolute_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_animation_relative_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_cinematic_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_cinematic_scene_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_field_of_view_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_first_person_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_set_pan_evaluate(short function_index, long thread_index, bool initialize);
void scripted_camera_time_in_hs_ticks_evaluate(short function_index, long thread_index, bool initialize);
void scripted_foley_predict_evaluate(short function_index, long thread_index, bool initialize);
void scripted_game_sound_player_effects_set_global_effect_evaluate(short function_index, long thread_index, bool initialize);
void scripted_game_sound_player_effects_set_global_effect_scale_evaluate(short function_index, long thread_index, bool initialize);
void scripted_looping_sound_set_alternate_evaluate(short function_index, long thread_index, bool initialize);
void scripted_looping_sound_set_scale_evaluate(short function_index, long thread_index, bool initialize);
void scripted_looping_sound_start_evaluate(short function_index, long thread_index, bool initialize);
void scripted_looping_sound_stop_evaluate(short function_index, long thread_index, bool initialize);
void scripted_looping_sound_stop_immediately_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_control_set_camera_control_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_effect_screen_fade_in_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_effect_screen_fade_out_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_effect_set_rotation_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_effect_set_rumble_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_effect_set_translation_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_effect_start_evaluate(short function_index, long thread_index, bool initialize);
void scripted_player_effect_stop_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_language_time_explicit_hs_ticks_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_mark_as_outro_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_new_3d_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_new_cutscene_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_new_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_new_with_effect_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_predict_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_stop_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_time_explicit_hs_ticks_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_time_legacy_do_not_use_evaluate(short function_index, long thread_index, bool initialize);
void scripted_sound_trigger_evaluate(short function_index, long thread_index, bool initialize);
void scripting_game_sound_enable_ambience_details_evaluate(short function_index, long thread_index, bool initialize);
void scripting_game_sound_set_global_environment_evaluate(short function_index, long thread_index, bool initialize);
void scripting_game_sound_suppress_ambience_update_on_revert_evaluate(short function_index, long thread_index, bool initialize);
void scripting_gamer_has_achievement_by_name_evaluate(short function_index, long thread_index, bool initialize);
void scripting_grant_achievement_by_name_evaluate(short function_index, long thread_index, bool initialize);
void scripting_sound_class_enable_ducker_evaluate(short function_index, long thread_index, bool initialize);
void scripting_sound_class_set_gain_db_evaluate(short function_index, long thread_index, bool initialize);
void scripting_sound_class_set_gain_evaluate(short function_index, long thread_index, bool initialize);
void unit_add_starting_profile_equipment_evaluate(short function_index, long thread_index, bool initialize);
void unit_custom_animation_at_frame_evaluate(short function_index, long thread_index, bool initialize);
void unit_custom_animation_relative_at_frame_evaluate(short function_index, long thread_index, bool initialize);
void unit_enable_eye_tracking_evaluate(short function_index, long thread_index, bool initialize);
void unit_get_custom_animation_scripting_ticks_remaining_evaluate(short function_index, long thread_index, bool initialize);
void unit_get_team_index_evaluate(short function_index, long thread_index, bool initialize);
void unit_is_playing_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void unit_kill_evaluate(short function_index, long thread_index, bool initialize);
void unit_kill_silent_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_actively_controlled_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_aim_without_turning_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_board_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_can_blink_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_close_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_doesnt_drop_items_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_enter_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_exit_vehicle2_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_exit_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_get_enterable_by_player_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_get_grenade_count_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_has_any_equipment_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_has_equipment_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_has_weapon_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_has_weapon_readied_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_impervious_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_in_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_is_emitting_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_lower_weapon_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_magic_melee_attack_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_object_get_turret_count_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_object_get_turret_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_open_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_raise_weapon_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_active_camo_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_animation_mode_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_current_vitality_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_emotion_by_name_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_emotion_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_enterable_by_player_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_integrated_flashlight_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_maximum_vitality_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_set_only_takes_damage_from_players_team_bit_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_start_user_animation_list_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_stop_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_suspended_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_unit_driver_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_unit_gunner_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_unit_riders_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_vehicle_test_seat_evaluate(short function_index, long thread_index, bool initialize);
void unit_scripting_vehicle_test_seat_list_evaluate(short function_index, long thread_index, bool initialize);
void unit_set_prefer_tight_camera_track_evaluate(short function_index, long thread_index, bool initialize);
void unit_start_user_animation_evaluate(short function_index, long thread_index, bool initialize);
void unit_start_user_animation_loop_evaluate(short function_index, long thread_index, bool initialize);
void unit_start_user_animation_relative_evaluate(short function_index, long thread_index, bool initialize);
void unit_start_user_animation_relative_loop_evaluate(short function_index, long thread_index, bool initialize);
void units_scripting_set_current_vitality_evaluate(short function_index, long thread_index, bool initialize);
void units_scripting_set_maximum_vitality_evaluate(short function_index, long thread_index, bool initialize);
void user_interface_objectives_clear_evaluate(short function_index, long thread_index, bool initialize);
void user_interface_primary_objectives_finish_up_to_evaluate(short function_index, long thread_index, bool initialize);
void user_interface_primary_objectives_show_up_to_evaluate(short function_index, long thread_index, bool initialize);
void user_interface_secondary_objective_finish_evaluate(short function_index, long thread_index, bool initialize);
void user_interface_secondary_objective_make_unavailable_evaluate(short function_index, long thread_index, bool initialize);
void user_interface_secondary_objective_show_evaluate(short function_index, long thread_index, bool initialize);
void vehicle_count_bipeds_killed_evaluate(short function_index, long thread_index, bool initialize);
void vehicle_enable_ghost_effects_evaluate(short function_index, long thread_index, bool initialize);
void vehicle_hover_evaluate(short function_index, long thread_index, bool initialize);
void vehicle_scripting_load_magic_evaluate(short function_index, long thread_index, bool initialize);
void vehicle_scripting_unload_evaluate(short function_index, long thread_index, bool initialize);
void vehicle_set_auto_turret_evaluate(short function_index, long thread_index, bool initialize);
void vs_abort_on_vehicle_exit_thread_1_evaluate(short function_index, long thread_index, bool initialize);
void vs_cast_1_evaluate(short function_index, long thread_index, bool initialize);
void vs_cast_2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cast_3_evaluate(short function_index, long thread_index, bool initialize);
void vs_cast_4_evaluate(short function_index, long thread_index, bool initialize);
void vs_cast_5_evaluate(short function_index, long thread_index, bool initialize);
void vs_cast_6_evaluate(short function_index, long thread_index, bool initialize);
void vs_cast_7_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_abort_on_alert2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_abort_on_combat_status2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_abort_on_damage2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_abort_on_vehicle_exit2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_action_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_aim_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_aim_object_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_aim_player_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_approach_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_approach_player_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_approach_stop_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_boost_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_crouch2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_crouch_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_deploy_turret_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_die_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_draw_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_enable_dialogue_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_enable_looking_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_enable_moving_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_enable_pathfinding_failsafe_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_enable_targeting_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_face_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_face_object_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_face_player_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_fly_by2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_fly_by_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_fly_to2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_fly_to_and_face2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_fly_to_and_face_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_fly_to_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_force_combat_status_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_by2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_by_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_to2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_to_and_face_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_to_and_posture_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_to_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_to_nearest_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_to_vehicle2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_go_to_vehicle_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_grenade_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_ignore_obstacles_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_jump_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_jump_to_point_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_look_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_look_object_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_look_player_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_melee_direction_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_move_in_direction_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_movement_mode_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_moving_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_pause_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_play_line_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_play_sound2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_play_sound3_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_play_sound_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_player_melee_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_posture_exit_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_posture_set_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_set_pathfinding_radius_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_set_style_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_shoot_at_point_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_shoot_at_target2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_shoot_at_target_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_smash_direction_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_start_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_start_looping_custom_animation2_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_start_looping_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_stop_custom_animation_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_stop_sound_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_stow_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_suppress_dialogue_global_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_swarm_from_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_swarm_to_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_teleport_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_turn_sharpness_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_vehicle_speed_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_vehicle_speed_instantaneous_evaluate(short function_index, long thread_index, bool initialize);
void vs_cs_vocalize_evaluate(short function_index, long thread_index, bool initialize);
void vs_release_all_thread_0_evaluate(short function_index, long thread_index, bool initialize);
void vs_release_thread_1_evaluate(short function_index, long thread_index, bool initialize);
void vs_reserve_thread_2_evaluate(short function_index, long thread_index, bool initialize);
void vs_reserve_thread_3_evaluate(short function_index, long thread_index, bool initialize);
void vs_role_evaluate(short function_index, long thread_index, bool initialize);
void vs_set_cleanup_script_thread_1_evaluate(short function_index, long thread_index, bool initialize);
void weapon_hold_trigger_hs_evaluate(short function_index, long thread_index, bool initialize);

static const s_hs_function_definition_storage<1> k_hs_fn_2b35c = { _hs_type_passthrough, 0x200, hs_evaluate_begin, (void *)"<expression(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b36c = { _hs_type_passthrough, 0x200, hs_evaluate_begin_random, (void *)"<expression(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b37c = { _hs_type_passthrough, 0x200, hs_evaluate_if, (void *)"<boolean> <then> [<else>]", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b38c = { _hs_type_passthrough, 0x200, 0, (void *)"(<boolean1> <result1>) [(<boolean2> <result2>) [...]]", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b39c = { _hs_type_passthrough, 0x200, hs_evaluate_set, (void *)"<variable name> <expression>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b3ac = { _hs_type_boolean, 0x200, hs_evaluate_logical, (void *)"<boolean(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b3bc = { _hs_type_boolean, 0x200, hs_evaluate_logical, (void *)"<boolean(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b3cc = { _hs_type_real, 0x200, hs_evaluate_arithmetic, (void *)"<number(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b3dc = { _hs_type_real, 0x200, hs_evaluate_arithmetic, (void *)"<number> <number>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b3ec = { _hs_type_real, 0x200, hs_evaluate_arithmetic, (void *)"<number(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b3fc = { _hs_type_real, 0x200, hs_evaluate_arithmetic, (void *)"<number> <number>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b40c = { _hs_type_real, 0x200, hs_evaluate_arithmetic, (void *)"<number(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b41c = { _hs_type_real, 0x200, hs_evaluate_arithmetic, (void *)"<number(s)>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b42c = { _hs_type_boolean, 0x200, hs_evaluate_equality, (void *)"<expression> <expression>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b43c = { _hs_type_boolean, 0x200, hs_evaluate_equality, (void *)"<expression> <expression>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b44c = { _hs_type_boolean, 0x200, hs_evaluate_inequality, (void *)"<number> <number>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b45c = { _hs_type_boolean, 0x200, hs_evaluate_inequality, (void *)"<number> <number>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b46c = { _hs_type_boolean, 0x200, hs_evaluate_inequality, (void *)"<number> <number>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b47c = { _hs_type_boolean, 0x200, hs_evaluate_inequality, (void *)"<number> <number>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b48c = { _hs_type_void, 0x200, hs_evaluate_sleep, (void *)"<short> [<script>]", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b49c = { _hs_type_void, 0x200, hs_evaluate_sleep_forever, (void *)"[<script>]", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b4ac = { _hs_type_boolean, 0x200, hs_evaluate_sleep_until, (void *)"<boolean> [<short>]", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b4bc = { _hs_type_void, 0x200, hs_evaluate_wake, (void *)"<script name>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b4cc = { _hs_type_void, 0x200, hs_evaluate_inspect, (void *)"<expression>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b4dc = { _hs_type_unit, 0x200, hs_evaluate_object_cast_up, (void *)"<object>", 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b2b4 = { _hs_type_boolean, 0, hs_not_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_2b4ec = { _hs_type_real, 0, hs_pin_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b504 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b518 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b52c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b540 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b554 = { _hs_type_void, 0, hs_enable_debug_scripting_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b568 = { _hs_type_void, 0, hs_enable_debug_globals_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b57c = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b590 = { _hs_type_void, 0, hs_scripting_kill_all_threads_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b5a0 = { _hs_type_long_integer, 0, hs_scripting_get_executing_thread_index_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b5b0 = { _hs_type_void, 0, hs_scripting_kill_running_thread_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b5c4 = { _hs_type_boolean, 0, hs_script_started, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b5d8 = { _hs_type_boolean, 0, hs_script_finished_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b5ec = { _hs_type_object_list, 0, hs_players_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b5fc = { _hs_type_void, 0, scenario_kill_trigger_volume_enable_evaluate, 0, 1, { _hs_type_trigger_volume } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b610 = { _hs_type_void, 0, scenario_kill_trigger_volume_disable_evaluate, 0, 1, { _hs_type_trigger_volume } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b624 = { _hs_type_void, 0, hs_teleport_players_not_in_trigger_volume_evaluate, 0, 2, { _hs_type_trigger_volume, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b638 = { _hs_type_boolean, 0, scenario_trigger_volume_test_object_evaluate, 0, 2, { _hs_type_trigger_volume, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b64c = { _hs_type_boolean, 0, hs_trigger_volume_test_objects_any_evaluate, 0, 2, { _hs_type_trigger_volume, _hs_type_object_list } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b660 = { _hs_type_boolean, 0, hs_trigger_volume_test_objects_all_evaluate, 0, 2, { _hs_type_trigger_volume, _hs_type_object_list } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b674 = { _hs_type_boolean, 0, scenario_trigger_volume_test_players_evaluate, 0, 1, { _hs_type_trigger_volume } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b688 = { _hs_type_boolean, 0, scenario_trigger_volume_test_players_all_evaluate, 0, 1, { _hs_type_trigger_volume } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b69c = { _hs_type_object_list, 0, scenario_trigger_volume_return_objects_evaluate, 0, 1, { _hs_type_trigger_volume } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b6b0 = { _hs_type_object_list, 0, scenario_trigger_volume_return_objects_by_type_evaluate, 0, 2, { _hs_type_trigger_volume, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b6c4 = { _hs_type_void, 0, hs_object_list_get_element_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b6d8 = { _hs_type_object, 0, object_at_index_evaluate, 0, 2, { _hs_type_object_list, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b6ec = { _hs_type_short_integer, 0, object_list_count_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b700 = { _hs_type_short_integer, 0, object_list_count_excluding_dead_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b714 = { _hs_type_void, 0, hs_effect_new_evaluate, 0, 2, { _hs_type_effect, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b728 = { _hs_type_void, 0, hs_effect_new_random_evaluate, 0, 2, { _hs_type_effect, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b73c = { _hs_type_void, 0, hs_effect_new_at_ai_point_evaluate, 0, 2, { _hs_type_effect, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2b750 = { _hs_type_void, 0, hs_effect_new_from_object_marker_evaluate, 0, 3, { _hs_type_effect, _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b768 = { _hs_type_void, 0, hs_effect_new_on_ground_evaluate, 0, 2, { _hs_type_effect, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b77c = { _hs_type_void, 0, hs_damage_new_evaluate, 0, 2, { _hs_type_damage, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b790 = { _hs_type_void, 0, hs_damage_object_effect_list_evaluate, 0, 2, { _hs_type_damage, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b7a4 = { _hs_type_void, 0, hs_damage_objects_effect_evaluate, 0, 2, { _hs_type_damage, _hs_type_object_list } };
static const s_hs_function_definition_storage<3> k_hs_fn_2b7b8 = { _hs_type_void, 0, hs_damage_object_list_evaluate, 0, 3, { _hs_type_object, _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2b7d0 = { _hs_type_void, 0, hs_damage_objects_evaluate, 0, 3, { _hs_type_object_list, _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b7e8 = { _hs_type_void, 0, hs_damage_players_evaluate, 0, 1, { _hs_type_damage } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b7fc = { _hs_type_void, 0, scenario_soft_ceiling_enable_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b810 = { _hs_type_void, 0, hs_object_create_evaluate, 0, 1, { _hs_type_object_name } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b824 = { _hs_type_void, 0, hs_object_create_clone_evaluate, 0, 1, { _hs_type_object_name } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b838 = { _hs_type_void, 0, hs_object_create_anew_evaluate, 0, 1, { _hs_type_object_name } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b84c = { _hs_type_void, 0, hs_object_create_if_needed_evaluate, 0, 1, { _hs_type_object_name } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b860 = { _hs_type_void, 0, hs_object_create_containing_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b874 = { _hs_type_void, 0, hs_object_create_clone_containing_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b888 = { _hs_type_void, 0, hs_object_create_anew_containing_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b89c = { _hs_type_void, 0, hs_objects_create_by_name_evaluate, 0, 1, { _hs_type_folder } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b8b0 = { _hs_type_void, 0, hs_object_destroy_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b8c4 = { _hs_type_void, 0, hs_object_destroy_containing_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b8d8 = { _hs_type_void, 0, hs_object_destroy_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b8e8 = { _hs_type_void, 0, hs_object_destroy_all_type_mask_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b8fc = { _hs_type_void, 0, hs_objects_delete_by_definition_evaluate, 0, 1, { _hs_type_object_definition } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b910 = { _hs_type_void, 0, hs_objects_destroy_by_name_evaluate, 0, 1, { _hs_type_folder } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b924 = { _hs_type_void, 0, hs_object_hide_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b938 = { _hs_type_void, 0, hs_object_set_lightmap_shadowless_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b94c = { _hs_type_real, 0, giant_get_slider_value_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b960 = { _hs_type_void, 0, hs_object_set_shadowless_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2b974 = { _hs_type_void, 0, object_scripting_set_function_variable_evaluate, 0, 4, { _hs_type_object, _hs_type_string_id, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b98c = { _hs_type_void, 0, object_scripting_clear_function_variable_evaluate, 0, 2, { _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b9a0 = { _hs_type_void, 0, object_scripting_clear_all_function_variables_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b9b4 = { _hs_type_void, 0, object_scripting_dynamic_simulation_disable_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b9c8 = { _hs_type_void, 0, object_scripting_set_phantom_power_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2b9dc = { _hs_type_void, 0, object_scripting_wake_physics_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2b9f0 = { _hs_type_void, 0, object_set_ranged_attack_inhibited_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ba04 = { _hs_type_void, 0, object_set_melee_attack_inhibited_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ba18 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ba28 = { _hs_type_real, 0, object_scripting_get_health_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ba3c = { _hs_type_real, 0, object_scripting_get_shield_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2ba50 = { _hs_type_void, 0, object_scripting_set_shield_effect_evaluate, 0, 3, { _hs_type_object, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ba68 = { _hs_type_void, 0, object_scripting_set_physics_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ba7c = { _hs_type_object, 0, object_scripting_get_parent_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<4> k_hs_fn_2ba90 = { _hs_type_void, 0, objects_scripting_attach_evaluate, 0, 4, { _hs_type_object, _hs_type_string_id, _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2baa8 = { _hs_type_object, 0, object_at_marker_evaluate, 0, 2, { _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2babc = { _hs_type_void, 0, objects_scripting_detach_evaluate, 0, 2, { _hs_type_object, _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2bad0 = { _hs_type_void, 0, objects_scripting_set_scale_evaluate, 0, 3, { _hs_type_object, _hs_type_real, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bae8 = { _hs_type_void, 0, object_scripting_set_velocity_evaluate, 0, 2, { _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bafc = { _hs_type_void, 0, object_set_timeout_evaluate, 0, 2, { _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bb10 = { _hs_type_void, 0, object_set_lifetime_evaluate, 0, 2, { _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2bb24 = { _hs_type_void, 0, object_scripting_set_velocity2_evaluate, 0, 4, { _hs_type_object, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bb3c = { _hs_type_void, 0, object_scripting_set_deleted_when_deactivated_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bb50 = { _hs_type_void, 0, hs_print_evaluate, 0, 2, { _hs_type_object, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bb64 = { _hs_type_boolean, 0, object_model_target_destroyed_evaluate, 0, 2, { _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bb78 = { _hs_type_short_integer, 0, object_model_targets_destroyed_evaluate, 0, 2, { _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<3> k_hs_fn_2bb8c = { _hs_type_void, 0, object_damage_damage_section_evaluate, 0, 3, { _hs_type_object, _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bba4 = { _hs_type_void, 0, object_scripting_cannot_die_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bbb8 = { _hs_type_boolean, 0, object_scripting_vitality_pinned_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bbcc = { _hs_type_void, 0, garbage_collect_now_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bbdc = { _hs_type_void, 0, garbage_collect_unsafe_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bbec = { _hs_type_void, 0, game_engine_garbage_collect_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bbfc = { _hs_type_void, 0, object_cannot_take_damage_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bc10 = { _hs_type_void, 0, object_can_take_damage_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bc24 = { _hs_type_void, 0, object_cinematic_lod_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bc38 = { _hs_type_void, 0, object_cinematic_collision_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bc4c = { _hs_type_void, 0, object_cinematic_visibility_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bc60 = { _hs_type_void, 0, hs_objects_predict_high_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bc74 = { _hs_type_void, 0, hs_objects_predict_high_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bc88 = { _hs_type_void, 0, hs_objects_predict_low_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bc9c = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_object_definition } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bcb0 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_object_definition } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bcc4 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_object_definition } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bcd8 = { _hs_type_void, 0, hs_object_teleport_evaluate, 0, 2, { _hs_type_object, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bcec = { _hs_type_void, 0, hs_object_teleport_to_point_evaluate, 0, 2, { _hs_type_object, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bd00 = { _hs_type_void, 0, hs_object_set_facing_evaluate, 0, 2, { _hs_type_object, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bd14 = { _hs_type_void, 0, hs_object_set_shield_evaluate, 0, 2, { _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bd28 = { _hs_type_void, 0, hs_object_set_shield_stun_evaluate, 0, 2, { _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bd3c = { _hs_type_void, 0, hs_object_set_shield_stun_infinite_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2bd50 = { _hs_type_void, 0, hs_object_set_permutation_evaluate, 0, 3, { _hs_type_object, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<3> k_hs_fn_2bd68 = { _hs_type_void, 0, hs_object_set_region_state_evaluate, 0, 3, { _hs_type_object, _hs_type_string_id, _hs_type_model_state } };
static const s_hs_function_definition_storage<3> k_hs_fn_2bd80 = { _hs_type_boolean, 0, hs_objects_can_see_object_evaluate, 0, 3, { _hs_type_object_list, _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2bd98 = { _hs_type_boolean, 0, hs_objects_can_see_flag_evaluate, 0, 3, { _hs_type_object_list, _hs_type_cutscene_flag, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bdb0 = { _hs_type_real, 0, hs_objects_distance_to_object_evaluate, 0, 2, { _hs_type_object_list, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bdc4 = { _hs_type_real, 0, hs_objects_distance_to_flag_evaluate, 0, 2, { _hs_type_object_list, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bdd8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_2bde8 = { _hs_type_void, 0, hs_print_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2be00 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_shader } };
static const s_hs_function_definition_storage<1> k_hs_fn_2be14 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_bitmap } };
static const s_hs_function_definition_storage<1> k_hs_fn_2be28 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2be38 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2be48 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2be5c = { _hs_type_object_list, 0, game_engine_get_game_object_list_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2be6c = { _hs_type_short_integer, 0, hs_random_range_evaluate, 0, 2, { _hs_type_short_integer, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2be80 = { _hs_type_real, 0, hs_real_random_range_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2be94 = { _hs_type_void, 0, physics_constants_reset_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bea4 = { _hs_type_void, 0, physics_constants_set_gravity_halo_relative_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2beb8 = { _hs_type_void, 0, global_physics_velocity_frame_set_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bed0 = { _hs_type_void, 0, disable_character_ground_adhesion_forces_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bee4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bef4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bf08 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bf18 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bf28 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bf38 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bf4c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bf5c = { _hs_type_void, 0, breakable_surfaces_enable_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bf70 = { _hs_type_void, 0, breakable_surfaces_reset_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bf80 = { _hs_type_boolean, 0, recorded_animation_play_evaluate, 0, 2, { _hs_type_unit, _hs_type_cutscene_recording } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bf94 = { _hs_type_boolean, 0, recorded_animation_play_and_delete_evaluate, 0, 2, { _hs_type_unit, _hs_type_cutscene_recording } };
static const s_hs_function_definition_storage<2> k_hs_fn_2bfa8 = { _hs_type_boolean, 0, recorded_animation_play_and_hover_evaluate, 0, 2, { _hs_type_vehicle, _hs_type_cutscene_recording } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bfbc = { _hs_type_void, 0, recorded_animation_kill_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bfd0 = { _hs_type_short_integer, 0, recorded_animation_get_time_left_for_scripting_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bfe4 = { _hs_type_boolean, 0, lights_enable_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2bff8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c008 = { _hs_type_void, 0, hs_print_evaluate, 0, 4, { _hs_type_boolean, _hs_type_object, _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c020 = { _hs_type_void, 0, render_texture_camera_set_object_marker_evaluate, 0, 3, { _hs_type_object, _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c038 = { _hs_type_void, 0, render_texture_camera_set_position_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c050 = { _hs_type_void, 0, render_texture_camera_set_target_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c068 = { _hs_type_void, 0, render_texture_camera_position_object_evaluate, 0, 2, { _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c07c = { _hs_type_void, 0, render_texture_camera_target_object_evaluate, 0, 2, { _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c090 = { _hs_type_void, 0, render_texture_camera_set_position_offset_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c0a8 = { _hs_type_void, 0, render_texture_camera_on_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c0b8 = { _hs_type_void, 0, render_texture_camera_on_with_dynamic_lights_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c0c8 = { _hs_type_void, 0, render_texture_camera_off_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c0d8 = { _hs_type_void, 0, render_texture_camera_set_aspect_ratio_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c0ec = { _hs_type_void, 0, render_texture_camera_set_resolution_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c100 = { _hs_type_void, 0, render_texture_camera_render_mode_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c114 = { _hs_type_void, 0, render_texture_camera_set_field_of_view_degrees_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c128 = { _hs_type_void, 0, render_texture_camera_set_field_of_view_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c13c = { _hs_type_void, 0, render_texture_camera_render_lights_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c150 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c164 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c178 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c18c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c1a0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c1b4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c1c8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c1dc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c1f0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c204 = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c21c = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c234 = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c24c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c260 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c274 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c288 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c298 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c2a8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c2bc = { _hs_type_void, 0, render_postprocess_reset_color_tweaking_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c2cc = { _hs_type_void, 0, scenery_animation_start_evaluate, 0, 3, { _hs_type_scenery, _hs_type_animation_graph, _hs_type_string_id } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c2e4 = { _hs_type_void, 0, scenery_animation_start_loop_evaluate, 0, 3, { _hs_type_scenery, _hs_type_animation_graph, _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c2fc = { _hs_type_void, 0, scenery_animation_start_relative_evaluate, 0, 4, { _hs_type_scenery, _hs_type_animation_graph, _hs_type_string_id, _hs_type_object } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c314 = { _hs_type_void, 0, scenery_animation_start_relative_loop_evaluate, 0, 4, { _hs_type_scenery, _hs_type_animation_graph, _hs_type_string_id, _hs_type_object } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c32c = { _hs_type_void, 0, scenery_animation_start_at_frame_evaluate, 0, 4, { _hs_type_scenery, _hs_type_animation_graph, _hs_type_string_id, _hs_type_short_integer } };
static const s_hs_function_definition_storage<5> k_hs_fn_2c344 = { _hs_type_void, 0, scenery_animation_start_relative_at_frame_evaluate, 0, 5, { _hs_type_scenery, _hs_type_animation_graph, _hs_type_string_id, _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c360 = { _hs_type_void, 0, scenery_animation_start_idle_evaluate, 0, 1, { _hs_type_scenery } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c374 = { _hs_type_short_integer, 0, scenery_animation_get_ticks_remaining_for_scripting_evaluate, 0, 1, { _hs_type_scenery } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c388 = { _hs_type_void, 0, unit_scripting_can_blink_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c39c = { _hs_type_void, 0, unit_scripting_set_active_camo_evaluate, 0, 3, { _hs_type_unit, _hs_type_boolean, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c3b4 = { _hs_type_void, 0, unit_scripting_open_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c3c8 = { _hs_type_void, 0, unit_scripting_close_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c3dc = { _hs_type_void, 0, unit_kill_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c3f0 = { _hs_type_void, 0, unit_kill_silent_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c404 = { _hs_type_boolean, 0, unit_scripting_is_emitting_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c418 = { _hs_type_short_integer, 0, unit_get_custom_animation_scripting_ticks_remaining_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c42c = { _hs_type_void, 0, unit_scripting_stop_custom_animation_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c440 = { _hs_type_boolean, 0, unit_start_user_animation_evaluate, 0, 4, { _hs_type_unit, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c458 = { _hs_type_boolean, 0, unit_start_user_animation_loop_evaluate, 0, 4, { _hs_type_unit, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_2c470 = { _hs_type_boolean, 0, unit_start_user_animation_relative_evaluate, 0, 5, { _hs_type_unit, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<5> k_hs_fn_2c48c = { _hs_type_boolean, 0, unit_start_user_animation_relative_loop_evaluate, 0, 5, { _hs_type_unit, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c4a8 = { _hs_type_boolean, 0, unit_scripting_start_user_animation_list_evaluate, 0, 4, { _hs_type_object_list, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_2c4c0 = { _hs_type_boolean, 0, unit_custom_animation_at_frame_evaluate, 0, 5, { _hs_type_unit, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<6> k_hs_fn_2c4dc = { _hs_type_boolean, 0, unit_custom_animation_relative_at_frame_evaluate, 0, 6, { _hs_type_unit, _hs_type_animation_graph, _hs_type_string_id, _hs_type_string_id, _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c4f8 = { _hs_type_boolean, 0, unit_is_playing_custom_animation_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c50c = { _hs_type_void, 0, object_set_custom_animations_hold_on_last_frame_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c520 = { _hs_type_void, 0, object_set_custom_animations_prevent_lipsync_head_movement_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c534 = { _hs_type_boolean, 0, animation_manager_add_preferred_animation_evaluate, 0, 2, { _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c548 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c558 = { _hs_type_void, 0, unit_scripting_actively_controlled_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c56c = { _hs_type_short_integer, 0, unit_get_team_index_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c580 = { _hs_type_void, 0, unit_scripting_aim_without_turning_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c594 = { _hs_type_void, 0, unit_scripting_set_enterable_by_player_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c5a8 = { _hs_type_boolean, 0, unit_scripting_get_enterable_by_player_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c5bc = { _hs_type_void, 0, unit_scripting_set_only_takes_damage_from_players_team_bit_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c5d0 = { _hs_type_void, 0, unit_scripting_enter_vehicle_evaluate, 0, 3, { _hs_type_unit, _hs_type_vehicle, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c5e8 = { _hs_type_void, 0, unit_scripting_immune_to_falling_damage_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c5fc = { _hs_type_short_integer, 0, unit_scripting_object_get_turret_count_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c610 = { _hs_type_vehicle, 0, unit_scripting_object_get_turret_evaluate, 0, 2, { _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c624 = { _hs_type_void, 0, unit_scripting_board_vehicle_evaluate, 0, 2, { _hs_type_unit, _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c638 = { _hs_type_void, 0, unit_scripting_set_emotion_evaluate, 0, 4, { _hs_type_unit, _hs_type_long_integer, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c650 = { _hs_type_void, 0, unit_scripting_set_emotion_by_name_evaluate, 0, 4, { _hs_type_unit, _hs_type_string_id, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c668 = { _hs_type_void, 0, unit_enable_eye_tracking_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c67c = { _hs_type_void, 0, unit_scripting_set_integrated_flashlight_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c690 = { _hs_type_boolean, 0, unit_scripting_in_vehicle_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c6a4 = { _hs_type_boolean, 0, unit_scripting_vehicle_test_seat_list_evaluate, 0, 3, { _hs_type_vehicle, _hs_type_string_id, _hs_type_object_list } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c6bc = { _hs_type_boolean, 0, unit_scripting_vehicle_test_seat_evaluate, 0, 3, { _hs_type_vehicle, _hs_type_string_id, _hs_type_unit } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c6d4 = { _hs_type_void, 0, unit_set_prefer_tight_camera_track_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c6e8 = { _hs_type_void, 0, unit_scripting_exit_vehicle_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c6fc = { _hs_type_void, 0, unit_scripting_exit_vehicle2_evaluate, 0, 2, { _hs_type_unit, _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c710 = { _hs_type_void, 0, unit_scripting_set_maximum_vitality_evaluate, 0, 3, { _hs_type_unit, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c728 = { _hs_type_void, 0, units_scripting_set_maximum_vitality_evaluate, 0, 3, { _hs_type_object_list, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c740 = { _hs_type_void, 0, unit_scripting_set_current_vitality_evaluate, 0, 3, { _hs_type_unit, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c758 = { _hs_type_void, 0, units_scripting_set_current_vitality_evaluate, 0, 3, { _hs_type_object_list, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c770 = { _hs_type_short_integer, 0, vehicle_scripting_load_magic_evaluate, 0, 3, { _hs_type_object, _hs_type_unit_seat_mapping, _hs_type_object_list } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c788 = { _hs_type_short_integer, 0, vehicle_scripting_unload_evaluate, 0, 2, { _hs_type_object, _hs_type_unit_seat_mapping } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c79c = { _hs_type_void, 0, unit_scripting_set_animation_mode_evaluate, 0, 2, { _hs_type_unit, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c7b0 = { _hs_type_void, 0, unit_scripting_magic_melee_attack_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c7c0 = { _hs_type_object_list, 0, unit_scripting_unit_riders_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c7d4 = { _hs_type_unit, 0, unit_scripting_unit_driver_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c7e8 = { _hs_type_unit, 0, unit_scripting_unit_gunner_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c7fc = { _hs_type_real, 0, object_scripting_get_health_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c810 = { _hs_type_real, 0, object_scripting_get_shield_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c824 = { _hs_type_short_integer, 0, unit_scripting_get_grenade_count_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c838 = { _hs_type_boolean, 0, unit_scripting_has_weapon_evaluate, 0, 2, { _hs_type_unit, _hs_type_object_definition } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c84c = { _hs_type_boolean, 0, unit_scripting_has_weapon_readied_evaluate, 0, 2, { _hs_type_unit, _hs_type_object_definition } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c860 = { _hs_type_boolean, 0, unit_scripting_has_any_equipment_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c874 = { _hs_type_boolean, 0, unit_scripting_has_equipment_evaluate, 0, 2, { _hs_type_unit, _hs_type_object_definition } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c888 = { _hs_type_void, 0, unit_scripting_lower_weapon_evaluate, 0, 2, { _hs_type_unit, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c89c = { _hs_type_void, 0, unit_scripting_raise_weapon_evaluate, 0, 2, { _hs_type_unit, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c8b0 = { _hs_type_void, 0, unit_scripting_drop_support_weapon_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c8c4 = { _hs_type_void, 0, unit_scripting_spew_infection_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c8d8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c8ec = { _hs_type_void, 0, unit_scripting_doesnt_drop_items_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c900 = { _hs_type_void, 0, unit_scripting_impervious_evaluate, 0, 2, { _hs_type_object_list, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c914 = { _hs_type_void, 0, unit_scripting_suspended_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2c928 = { _hs_type_void, 0, unit_add_starting_profile_equipment_evaluate, 0, 4, { _hs_type_unit, _hs_type_starting_profile, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c940 = { _hs_type_void, 0, weapon_hold_trigger_hs_evaluate, 0, 3, { _hs_type_weapon, _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c958 = { _hs_type_void, 0, objects_enable_warthog_chaingun_light_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c96c = { _hs_type_void, 0, device_set_never_appears_locked_evaluate, 0, 2, { _hs_type_device, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c980 = { _hs_type_void, 0, device_set_power_evaluate, 0, 2, { _hs_type_device, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c994 = { _hs_type_real, 0, device_get_power_evaluate, 0, 1, { _hs_type_device } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c9a8 = { _hs_type_boolean, 0, device_set_desired_position_evaluate, 0, 2, { _hs_type_device, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c9bc = { _hs_type_real, 0, device_get_position_evaluate, 0, 1, { _hs_type_device } };
static const s_hs_function_definition_storage<2> k_hs_fn_2c9d0 = { _hs_type_void, 0, device_set_actual_position_evaluate, 0, 2, { _hs_type_device, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2c9e4 = { _hs_type_real, 0, device_group_get_value_evaluate, 0, 1, { _hs_type_device_group } };
static const s_hs_function_definition_storage<3> k_hs_fn_2c9f8 = { _hs_type_boolean, 0, device_group_set_desired_value_evaluate, 0, 3, { _hs_type_device, _hs_type_device_group, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ca10 = { _hs_type_void, 0, device_group_set_actual_value_evaluate, 0, 2, { _hs_type_device_group, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ca24 = { _hs_type_void, 0, device_one_sided_set_evaluate, 0, 2, { _hs_type_device, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ca38 = { _hs_type_void, 0, device_ignore_player_set_evaluate, 0, 2, { _hs_type_device, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ca4c = { _hs_type_void, 0, device_operates_automatically_set_evaluate, 0, 2, { _hs_type_device, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ca60 = { _hs_type_void, 0, device_closes_automatically_set_evaluate, 0, 2, { _hs_type_device, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ca74 = { _hs_type_void, 0, device_group_change_only_once_more_set_evaluate, 0, 2, { _hs_type_device_group, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_2ca88 = { _hs_type_boolean, 0, device_set_position_track_evaluate, 0, 3, { _hs_type_device, _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2caa0 = { _hs_type_boolean, 0, device_set_overlay_track_evaluate, 0, 2, { _hs_type_device, _hs_type_string_id } };
static const s_hs_function_definition_storage<6> k_hs_fn_2cab4 = { _hs_type_void, 0, device_animate_position_evaluate, 0, 6, { _hs_type_device, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_2cad0 = { _hs_type_void, 0, device_animate_overlay_evaluate, 0, 5, { _hs_type_device, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2caec = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cafc = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cb0c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cb1c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cb2c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cb40 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_short_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cb54 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cb64 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_any_tag } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cb78 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cb8c = { _hs_type_void, 0, ai_globals_set_ai_active_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cba0 = { _hs_type_boolean, 0, ai_globals_get_ai_active_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cbb0 = { _hs_type_void, 0, ai_globals_grenades_enabled_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cbc4 = { _hs_type_void, 0, ai_globals_dialogue_enable_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cbd8 = { _hs_type_void, 0, ai_globals_set_scripted_time_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cbec = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cbfc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cc10 = { _hs_type_object, 0, ai_scripting_get_unit_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cc24 = { _hs_type_unit, 0, ai_scripting_get_unit_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cc38 = { _hs_type_ai, 0, ai_scripting_get_squad_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cc4c = { _hs_type_ai, 0, ai_scripting_get_turret_ai_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2cc60 = { _hs_type_point_reference, 0, ai_scripting_random_point_evaluate, 0, 4, { _hs_type_point_reference, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cc78 = { _hs_type_point_reference, 0, ai_scripting_nearest_point_evaluate, 0, 2, { _hs_type_object, _hs_type_point_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cc8c = { _hs_type_long_integer, 0, ai_scripting_point_count_evaluate, 0, 1, { _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cca0 = { _hs_type_point_reference, 0, ai_scripting_point_set_get_point_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ccb4 = { _hs_type_void, 0, ai_scripting_attach_unit_evaluate, 0, 2, { _hs_type_unit, _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ccc8 = { _hs_type_void, 0, ai_scripting_attach_units_evaluate_hs, 0, 2, { _hs_type_object_list, _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ccdc = { _hs_type_void, 0, ai_scripting_detach_unit_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ccf0 = { _hs_type_void, 0, ai_scripting_detach_unit_list_evaluate, 0, 1, { _hs_type_object_list } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cd04 = { _hs_type_void, 0, ai_scripting_place_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cd18 = { _hs_type_void, 0, ai_scripting_place2_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cd2c = { _hs_type_void, 0, ai_scripting_place_in_vehicle_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cd40 = { _hs_type_void, 0, ai_scripting_cannot_die_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cd54 = { _hs_type_boolean, 0, ai_scripting_vitality_pinned_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cd68 = { _hs_type_void, 0, ai_scripting_resurrect_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cd7c = { _hs_type_void, 0, ai_scripting_kill_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cd90 = { _hs_type_void, 0, ai_scripting_kill_silent_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cda4 = { _hs_type_void, 0, ai_scripting_erase_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cdb8 = { _hs_type_void, 0, ai_scripting_erase_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cdc8 = { _hs_type_void, 0, ai_scripting_disposable_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cddc = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cdf0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce00 = { _hs_type_void, 0, ai_scripting_set_deaf_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce14 = { _hs_type_void, 0, ai_scripting_set_blind_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce28 = { _hs_type_void, 0, ai_scripting_set_weapon_up_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce3c = { _hs_type_void, 0, ai_scripting_set_objective_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce50 = { _hs_type_void, 0, ai_magically_see_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce64 = { _hs_type_void, 0, ai_magically_see_object_evaluate, 0, 2, { _hs_type_ai, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce78 = { _hs_type_void, 0, ai_scripting_set_active_camo_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ce8c = { _hs_type_void, 0, ai_scripting_suppress_combat_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cea0 = { _hs_type_void, 0, ai_scripting_migrate_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ceb4 = { _hs_type_void, 0, ai_scripting_allegiance_evaluate, 0, 2, { _hs_type_team, _hs_type_team } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cec8 = { _hs_type_void, 0, ai_scripting_allegiance_remove_evaluate, 0, 2, { _hs_type_team, _hs_type_team } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cedc = { _hs_type_void, 0, ai_scripting_allegiance_break_evaluate, 0, 2, { _hs_type_team, _hs_type_team } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cef0 = { _hs_type_void, 0, ai_scripting_braindead_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cf04 = { _hs_type_void, 0, ai_scripting_braindead_by_unit_evaluate, 0, 2, { _hs_type_object_list, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cf18 = { _hs_type_void, 0, ai_scripting_ignore_evaluate, 0, 2, { _hs_type_object_list, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cf2c = { _hs_type_void, 0, ai_scripting_prefer_target_evaluate, 0, 2, { _hs_type_object_list, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cf40 = { _hs_type_void, 0, ai_scripting_prefer_target_team_evaluate, 0, 2, { _hs_type_ai, _hs_type_team } };
static const s_hs_function_definition_storage<3> k_hs_fn_2cf54 = { _hs_type_void, 0, ai_scripting_set_scripted_target_evaluate, 0, 3, { _hs_type_ai, _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cf6c = { _hs_type_void, 0, ai_scripting_set_encounter_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2cf80 = { _hs_type_void, 0, ai_scripting_set_encounter_salience_evaluate, 0, 3, { _hs_type_ai, _hs_type_short_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2cf98 = { _hs_type_void, 0, ai_scripting_teleport_to_starting_location_if_outside_bsp_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cfac = { _hs_type_void, 0, ai_scripting_teleport_evaluate, 0, 2, { _hs_type_ai, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cfc0 = { _hs_type_void, 0, ai_scripting_bring_forward_evaluate, 0, 2, { _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2cfd4 = { _hs_type_short_integer, 0, ai_scripting_squad_migrate_form_evaluate, 0, 3, { _hs_type_ai, _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2cfec = { _hs_type_boolean, 0, ai_scripting_morph_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d000 = { _hs_type_boolean, 0, ai_scripting_biped_morph_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d014 = { _hs_type_void, 0, ai_scripting_renew_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d028 = { _hs_type_void, 0, ai_scripting_force_active_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d03c = { _hs_type_void, 0, ai_scripting_force_active_by_unit_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d050 = { _hs_type_void, 0, hs_print_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d064 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d074 = { _hs_type_void, 0, ai_scripting_berserk_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d088 = { _hs_type_void, 0, ai_scripting_set_team_evaluate, 0, 2, { _hs_type_ai, _hs_type_team } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d09c = { _hs_type_void, 0, hs_print_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d0b0 = { _hs_type_boolean, 0, animation_manager_add_preferred_animation_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d0c4 = { _hs_type_short_integer, 0, ai_fighting_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d0d8 = { _hs_type_short_integer, 0, ai_scripting_living_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d0ec = { _hs_type_real, 0, ai_scripting_living_fraction_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d100 = { _hs_type_short_integer, 0, ai_scripting_in_vehicle_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d114 = { _hs_type_short_integer, 0, ai_task_deaths_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d128 = { _hs_type_real, 0, ai_scripting_strength_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d13c = { _hs_type_short_integer, 0, ai_scripting_swarm_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d150 = { _hs_type_short_integer, 0, ai_scripting_nonswarm_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d164 = { _hs_type_object_list, 0, object_list_from_ai_reference_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d178 = { _hs_type_boolean, 0, game_teams_are_traitors_evaluate, 0, 2, { _hs_type_team, _hs_type_team } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d18c = { _hs_type_short_integer, 0, ai_spawn_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d1a0 = { _hs_type_ai, 0, object_get_ai_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<4> k_hs_fn_2d1b4 = { _hs_type_boolean, 0, animation_manager_add_preferred_animation_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d1cc = { _hs_type_boolean, 0, animation_manager_add_preferred_animation_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d1e4 = { _hs_type_boolean, 0, ai_scripting_set_task_evaluate, 0, 3, { _hs_type_ai, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d1fc = { _hs_type_boolean, 0, ai_scripting_set_task2_evaluate, 0, 2, { _hs_type_ai, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d210 = { _hs_type_short_integer, 0, ai_scripting_task_status_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d224 = { _hs_type_boolean, 0, ai_scripting_set_task_condition_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d238 = { _hs_type_boolean, 0, ai_scripting_leadership_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d24c = { _hs_type_boolean, 0, ai_scripting_leadership_all_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d260 = { _hs_type_short_integer, 0, ai_task_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d274 = { _hs_type_boolean, 0, ai_scripting_pathfinding_generate_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d284 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d294 = { _hs_type_void, 0, ai_scripting_set_activity_evaluate, 0, 2, { _hs_type_ai, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d2a8 = { _hs_type_void, 0, ai_scripting_abort_activity_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d2bc = { _hs_type_vehicle, 0, ai_vehicle_get_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d2d0 = { _hs_type_vehicle, 0, ai_vehicle_get_from_starting_location_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d2e4 = { _hs_type_boolean, 0, ai_vehicle_reserve_seat_evaluate, 0, 3, { _hs_type_vehicle, _hs_type_unit_seat_mapping, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d2fc = { _hs_type_boolean, 0, ai_vehicle_reserve_evaluate, 0, 2, { _hs_type_vehicle, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d310 = { _hs_type_ai, 0, ai_player_get_vehicle_squad_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d324 = { _hs_type_short_integer, 0, ai_vehicle_count_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d338 = { _hs_type_boolean, 0, ai_has_player_in_vehicle_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d34c = { _hs_type_boolean, 0, vehicle_has_player_evaluate, 0, 1, { _hs_type_vehicle } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d360 = { _hs_type_boolean, 0, ai_player_needs_vehicle_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d374 = { _hs_type_boolean, 0, ai_any_player_needs_vehicle_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d384 = { _hs_type_void, 0, ai_vehicle_enter_evaluate, 0, 3, { _hs_type_ai, _hs_type_unit, _hs_type_unit_seat_mapping } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d39c = { _hs_type_void, 0, ai_vehicle_enter2_evaluate, 0, 2, { _hs_type_ai, _hs_type_unit } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d3b0 = { _hs_type_void, 0, ai_vehicle_enter_immediate_evaluate, 0, 3, { _hs_type_ai, _hs_type_unit, _hs_type_unit_seat_mapping } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d3c8 = { _hs_type_void, 0, ai_vehicle_enter_immediate2_evaluate, 0, 2, { _hs_type_ai, _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d3dc = { _hs_type_short_integer, 0, ai_enter_squad_vehicles_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d3f0 = { _hs_type_void, 0, ai_scripting_exit_vehicle_evaluate, 0, 2, { _hs_type_ai, _hs_type_unit_seat_mapping } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d404 = { _hs_type_void, 0, ai_scripting_exit_vehicle2_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d418 = { _hs_type_boolean, 0, ai_vehicle_overturned_evaluate, 0, 1, { _hs_type_vehicle } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d42c = { _hs_type_void, 0, ai_vehicle_flip_evaluate, 0, 1, { _hs_type_vehicle } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d440 = { _hs_type_short_integer, 0, ai_scripting_combat_status_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d454 = { _hs_type_boolean, 0, flock_start_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d468 = { _hs_type_boolean, 0, flock_stop_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d47c = { _hs_type_boolean, 0, flock_create_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d490 = { _hs_type_boolean, 0, ai_scripting_flock_delete_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d4a4 = { _hs_type_boolean, 0, ai_scripting_flock_definition_set_evaluate, 0, 2, { _hs_type_string_id, _hs_type_any_tag } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d4b8 = { _hs_type_void, 0, ai_scripting_flock_delete, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d4cc = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d4e0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d4f0 = { _hs_type_boolean, 0, ai_scripting_wall_lean_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d504 = { _hs_type_real, 0, ai_play_line_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai_line } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d518 = { _hs_type_real, 0, ai_play_line_at_player_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai_line } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d52c = { _hs_type_real, 0, ai_play_line_on_object_evaluate, 0, 2, { _hs_type_object, _hs_type_ai_line } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d540 = { _hs_type_real, 0, ai_play_line_on_object_for_team, 0, 3, { _hs_type_object, _hs_type_ai_line, _hs_type_mp_team } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d558 = { _hs_type_short_integer, 0, ai_play_line_at_point_evaluate, 0, 3, { _hs_type_string_id, _hs_type_point_reference, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2d570 = { _hs_type_short_integer, 0, ai_play_line_at_point_variant_evaluate, 0, 4, { _hs_type_string_id, _hs_type_point_reference, _hs_type_short_integer, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d588 = { _hs_type_void, 0, campaign_metagame_set_enabled_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d59c = { _hs_type_void, 0, campaign_metagame_update_object_score_evaluate, 0, 2, { _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d5b0 = { _hs_type_void, 0, campaign_metagame_grant_profile_achievement_evaluate, 0, 2, { _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d5c4 = { _hs_type_void, 0, campaign_metagame_set_profile_bit_evaluate, 0, 2, { _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d5d8 = { _hs_type_boolean, 0, game_campaign_metagame_enabled_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d5e8 = { _hs_type_boolean, 0, game_player_level_at_least_zero_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d5f8 = { _hs_type_boolean, 0, game_player_level_at_least_one_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d608 = { _hs_type_boolean, 0, game_player_level_at_least_two_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d618 = { _hs_type_boolean, 0, game_player_level_at_least_three_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d628 = { _hs_type_void, 0, ai_attach_cs_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai_command_script } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d63c = { _hs_type_void, 0, ai_queue_cs_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai_command_script } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d650 = { _hs_type_void, 0, ai_stack_cs_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai_command_script } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d664 = { _hs_type_void, 0, vs_reserve_thread_2_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d678 = { _hs_type_void, 0, vs_reserve_thread_3_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2d690 = { _hs_type_boolean, 0, vs_cast_1_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer, _hs_type_string_id } };
static const s_hs_function_definition_storage<5> k_hs_fn_2d6a8 = { _hs_type_boolean, 0, vs_cast_2_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<6> k_hs_fn_2d6c4 = { _hs_type_boolean, 0, vs_cast_3_evaluate, 0, 6, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<7> k_hs_fn_2d6e0 = { _hs_type_boolean, 0, vs_cast_4_evaluate, 0, 7, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<8> k_hs_fn_2d700 = { _hs_type_boolean, 0, vs_cast_5_evaluate, 0, 8, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<9> k_hs_fn_2d720 = { _hs_type_boolean, 0, vs_cast_6_evaluate, 0, 9, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<10> k_hs_fn_2d744 = { _hs_type_boolean, 0, vs_cast_7_evaluate, 0, 10, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d768 = { _hs_type_ai, 0, vs_role_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d77c = { _hs_type_void, 0, cs_abort_on_alert_thread_1_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d790 = { _hs_type_void, 0, cs_abort_on_damage_thread_1_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d7a4 = { _hs_type_void, 0, cs_abort_on_combat_status_thread_1_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d7b8 = { _hs_type_void, 0, vs_abort_on_vehicle_exit_thread_1_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d7cc = { _hs_type_void, 0, cs_abort_on_alert_thread_1_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d7e0 = { _hs_type_void, 0, cs_abort_on_damage_thread_1_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d7f4 = { _hs_type_void, 0, cs_abort_on_combat_status_thread_1_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d808 = { _hs_type_void, 0, vs_abort_on_vehicle_exit_thread_1_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d81c = { _hs_type_void, 0, cs_cs_abort_on_alert2_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d830 = { _hs_type_void, 0, vs_cs_abort_on_alert2_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d844 = { _hs_type_void, 0, cs_cs_abort_on_damage2_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d858 = { _hs_type_void, 0, vs_cs_abort_on_damage2_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d86c = { _hs_type_void, 0, cs_cs_abort_on_combat_status2_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d880 = { _hs_type_void, 0, vs_cs_abort_on_combat_status2_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d894 = { _hs_type_void, 0, cs_cs_abort_on_vehicle_exit2_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d8a8 = { _hs_type_void, 0, vs_cs_abort_on_vehicle_exit2_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d8bc = { _hs_type_void, 0, vs_set_cleanup_script_thread_1_evaluate, 0, 1, { _hs_type_script } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d8d0 = { _hs_type_void, 0, vs_release_thread_1_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d8e4 = { _hs_type_void, 0, vs_release_all_thread_0_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d8f4 = { _hs_type_boolean, 0, cs_command_script_running_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai_command_script } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d908 = { _hs_type_boolean, 0, cs_command_script_queued_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai_command_script } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d91c = { _hs_type_short_integer, 0, cs_number_queued_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d930 = { _hs_type_boolean, 0, cs_cs_moving_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d940 = { _hs_type_boolean, 0, vs_cs_moving_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d954 = { _hs_type_boolean, 0, cs_running_atom_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d968 = { _hs_type_boolean, 0, cs_running_atom_movement_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d97c = { _hs_type_boolean, 0, cs_running_atom_action_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d990 = { _hs_type_boolean, 0, cs_running_atom_dialogue_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2d9a4 = { _hs_type_void, 0x100, cs_cs_fly_to_evaluate, 0, 1, { _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2d9b8 = { _hs_type_void, 0, vs_cs_fly_to_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d9d0 = { _hs_type_void, 0x100, cs_cs_fly_to2_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2d9e4 = { _hs_type_void, 0, vs_cs_fly_to2_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2d9fc = { _hs_type_void, 0x100, cs_cs_fly_to_and_face_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<4> k_hs_fn_2da10 = { _hs_type_void, 0, vs_cs_fly_to_and_face_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2da28 = { _hs_type_void, 0x100, cs_cs_fly_to_and_face2_evaluate, 0, 3, { _hs_type_point_reference, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2da40 = { _hs_type_void, 0, vs_cs_fly_to_and_face2_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2da5c = { _hs_type_void, 0x100, cs_cs_fly_by_evaluate, 0, 1, { _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2da70 = { _hs_type_void, 0, vs_cs_fly_by_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2da88 = { _hs_type_void, 0x100, cs_cs_fly_by2_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2da9c = { _hs_type_void, 0, vs_cs_fly_by2_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2dab4 = { _hs_type_void, 0x100, cs_cs_go_to_evaluate, 0, 1, { _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2dac8 = { _hs_type_void, 0, vs_cs_go_to_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2dae0 = { _hs_type_void, 0x100, cs_cs_go_to2_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2daf4 = { _hs_type_void, 0, vs_cs_go_to2_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2db0c = { _hs_type_void, 0x100, cs_cs_go_by_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<4> k_hs_fn_2db20 = { _hs_type_void, 0, vs_cs_go_by_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2db38 = { _hs_type_void, 0x100, cs_cs_go_by2_evaluate, 0, 3, { _hs_type_point_reference, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2db50 = { _hs_type_void, 0, vs_cs_go_by2_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2db6c = { _hs_type_void, 0x100, cs_cs_go_to_and_face_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<4> k_hs_fn_2db80 = { _hs_type_void, 0, vs_cs_go_to_and_face_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2db98 = { _hs_type_void, 0x100, cs_cs_go_to_and_posture_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dbac = { _hs_type_void, 0, vs_cs_go_to_and_posture_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2dbc4 = { _hs_type_void, 0x100, cs_cs_go_to_nearest_evaluate, 0, 1, { _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2dbd8 = { _hs_type_void, 0, vs_cs_go_to_nearest_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2dbf0 = { _hs_type_void, 0x100, cs_cs_move_in_direction_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2dc08 = { _hs_type_void, 0, vs_cs_move_in_direction_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2dc24 = { _hs_type_void, 0x100, cs_cs_move_to_destination_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2dc38 = { _hs_type_void, 0, vs_cs_move_to_destination_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2dc50 = { _hs_type_void, 0x100, cs_cs_move_to_destination_flag_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dc64 = { _hs_type_void, 0, vs_cs_move_to_destination_flag_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2dc7c = { _hs_type_void, 0x100, cs_cs_swarm_to_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dc90 = { _hs_type_void, 0, vs_cs_swarm_to_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2dca8 = { _hs_type_void, 0x100, cs_cs_swarm_from_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dcbc = { _hs_type_void, 0, vs_cs_swarm_from_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2dcd4 = { _hs_type_void, 0x100, cs_cs_pause_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2dce8 = { _hs_type_void, 0, vs_cs_pause_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2dd00 = { _hs_type_void, 0x100, cs_cs_grenade_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dd14 = { _hs_type_void, 0, vs_cs_grenade_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2dd2c = { _hs_type_void, 0x100, cs_cs_jump_evaluate, 0, 1, { _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2dd40 = { _hs_type_void, 0, vs_cs_jump_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<2> k_hs_fn_2dd58 = { _hs_type_void, 0x100, cs_cs_jump_to_point_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dd6c = { _hs_type_void, 0, vs_cs_jump_to_point_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2dd84 = { _hs_type_void, 0x100, cs_cs_action_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dd98 = { _hs_type_void, 0, vs_cs_action_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ddb0 = { _hs_type_void, 0x100, cs_cs_vocalize_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2ddc4 = { _hs_type_void, 0, vs_cs_vocalize_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2dddc = { _hs_type_void, 0x100, cs_cs_play_sound_evaluate, 0, 1, { _hs_type_sound } };
static const s_hs_function_definition_storage<3> k_hs_fn_2ddf0 = { _hs_type_void, 0, vs_cs_play_sound_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_sound } };
static const s_hs_function_definition_storage<2> k_hs_fn_2de08 = { _hs_type_void, 0x100, cs_cs_play_sound2_evaluate, 0, 2, { _hs_type_sound, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2de1c = { _hs_type_void, 0, vs_cs_play_sound2_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_sound, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2de34 = { _hs_type_void, 0x100, cs_cs_play_sound3_evaluate, 0, 3, { _hs_type_sound, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2de4c = { _hs_type_void, 0, vs_cs_play_sound3_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_sound, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2de68 = { _hs_type_void, 0x100, cs_cs_custom_animation_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2de7c = { _hs_type_void, 0, vs_cs_custom_animation_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2de94 = { _hs_type_void, 0x100, cs_cs_custom_animation_object_evaluate, 0, 2, { _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dea8 = { _hs_type_void, 0, vs_cs_custom_animation_object_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2dec0 = { _hs_type_void, 0x100, cs_cs_custom_animation_player_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2ded4 = { _hs_type_void, 0, vs_cs_custom_animation_player_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2deec = { _hs_type_void, 0x100, cs_cs_start_custom_animation_evaluate, 0, 3, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_2df04 = { _hs_type_void, 0, vs_cs_start_custom_animation_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2df20 = { _hs_type_void, 0x100, cs_cs_start_custom_animation2_evaluate, 0, 4, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<6> k_hs_fn_2df38 = { _hs_type_void, 0, vs_cs_start_custom_animation2_evaluate, 0, 6, { _hs_type_ai, _hs_type_boolean, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2df54 = { _hs_type_void, 0x100, cs_cs_start_custom_animation_extra_evaluate, 0, 3, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_2df6c = { _hs_type_void, 0, vs_cs_start_custom_animation_extra_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2df88 = { _hs_type_void, 0x100, cs_cs_start_custom_animation_extra_at_point_evaluate, 0, 4, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<6> k_hs_fn_2dfa0 = { _hs_type_void, 0, vs_cs_start_custom_animation_extra_at_point_evaluate, 0, 6, { _hs_type_ai, _hs_type_boolean, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2dfbc = { _hs_type_void, 0, cs_cs_start_looping_custom_animation_evaluate, 0, 3, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dfd4 = { _hs_type_void, 0, vs_cs_start_looping_custom_animation_evaluate, 0, 4, { _hs_type_ai, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2dfec = { _hs_type_void, 0, cs_cs_start_looping_custom_animation2_evaluate, 0, 4, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<5> k_hs_fn_2e004 = { _hs_type_void, 0, vs_cs_start_looping_custom_animation2_evaluate, 0, 5, { _hs_type_ai, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e020 = { _hs_type_void, 0x100, cs_cs_play_line_evaluate, 0, 1, { _hs_type_ai_line } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e034 = { _hs_type_void, 0, vs_cs_play_line_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_ai_line } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e04c = { _hs_type_void, 0x100, cs_cs_die_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e060 = { _hs_type_void, 0, vs_cs_die_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e078 = { _hs_type_void, 0x100, cs_cs_deploy_turret_evaluate, 0, 1, { _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e08c = { _hs_type_void, 0, vs_cs_deploy_turret_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<4> k_hs_fn_2e0a4 = { _hs_type_void, 0x100, cs_cs_approach_evaluate, 0, 4, { _hs_type_object, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<6> k_hs_fn_2e0bc = { _hs_type_void, 0, vs_cs_approach_evaluate, 0, 6, { _hs_type_ai, _hs_type_boolean, _hs_type_object, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e0d8 = { _hs_type_void, 0x100, cs_cs_approach_player_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2e0f0 = { _hs_type_void, 0, vs_cs_approach_player_evaluate, 0, 5, { _hs_type_ai, _hs_type_boolean, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e10c = { _hs_type_void, 0x100, cs_cs_go_to_vehicle_evaluate, 0, 1, { _hs_type_vehicle } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e120 = { _hs_type_void, 0, vs_cs_go_to_vehicle_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_vehicle } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e138 = { _hs_type_void, 0x100, cs_cs_go_to_vehicle2_evaluate, 0, 2, { _hs_type_vehicle, _hs_type_unit_seat_mapping } };
static const s_hs_function_definition_storage<4> k_hs_fn_2e14c = { _hs_type_void, 0, vs_cs_go_to_vehicle2_evaluate, 0, 4, { _hs_type_ai, _hs_type_boolean, _hs_type_vehicle, _hs_type_unit_seat_mapping } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e164 = { _hs_type_void, 0, cs_cs_set_style_evaluate, 0, 1, { _hs_type_style } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e178 = { _hs_type_void, 0, vs_cs_set_style_evaluate, 0, 2, { _hs_type_ai, _hs_type_style } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e18c = { _hs_type_void, 0, cs_cs_force_combat_status_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e1a0 = { _hs_type_void, 0, vs_cs_force_combat_status_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e1b4 = { _hs_type_void, 0, cs_cs_enable_targeting_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e1c8 = { _hs_type_void, 0, vs_cs_enable_targeting_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e1dc = { _hs_type_void, 0, cs_cs_enable_looking_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e1f0 = { _hs_type_void, 0, vs_cs_enable_looking_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e204 = { _hs_type_void, 0, cs_cs_enable_moving_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e218 = { _hs_type_void, 0, vs_cs_enable_moving_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e22c = { _hs_type_void, 0, cs_cs_enable_dialogue_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e240 = { _hs_type_void, 0, vs_cs_enable_dialogue_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e254 = { _hs_type_void, 0, cs_cs_activity_disabled_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e268 = { _hs_type_void, 0, vs_cs_activity_disabled_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e27c = { _hs_type_void, 0, cs_cs_suppress_dialogue_global_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e290 = { _hs_type_void, 0, vs_cs_suppress_dialogue_global_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e2a4 = { _hs_type_void, 0, cs_cs_look_evaluate, 0, 2, { _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e2b8 = { _hs_type_void, 0, vs_cs_look_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e2d0 = { _hs_type_void, 0, cs_cs_look_player_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e2e4 = { _hs_type_void, 0, vs_cs_look_player_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e2f8 = { _hs_type_void, 0, cs_cs_look_object_evaluate, 0, 2, { _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e30c = { _hs_type_void, 0, vs_cs_look_object_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e324 = { _hs_type_void, 0, cs_cs_aim_evaluate, 0, 2, { _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e338 = { _hs_type_void, 0, vs_cs_aim_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e350 = { _hs_type_void, 0, cs_cs_aim_player_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e364 = { _hs_type_void, 0, vs_cs_aim_player_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e378 = { _hs_type_void, 0, cs_cs_aim_object_evaluate, 0, 2, { _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e38c = { _hs_type_void, 0, vs_cs_aim_object_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e3a4 = { _hs_type_void, 0, cs_cs_face_evaluate, 0, 2, { _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e3b8 = { _hs_type_void, 0, vs_cs_face_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e3d0 = { _hs_type_void, 0, cs_cs_face_player_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e3e4 = { _hs_type_void, 0, vs_cs_face_player_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e3f8 = { _hs_type_void, 0, cs_cs_face_object_evaluate, 0, 2, { _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e40c = { _hs_type_void, 0, vs_cs_face_object_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e424 = { _hs_type_void, 0, cs_cs_shoot_at_target_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e438 = { _hs_type_void, 0, vs_cs_shoot_at_target_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e44c = { _hs_type_void, 0, cs_cs_shoot_at_target2_evaluate, 0, 2, { _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e460 = { _hs_type_void, 0, vs_cs_shoot_at_target2_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e478 = { _hs_type_void, 0, cs_cs_shoot_at_point_evaluate, 0, 2, { _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e48c = { _hs_type_void, 0, vs_cs_shoot_at_point_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_point_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e4a4 = { _hs_type_void, 0, cs_cs_shoot_at_point_enabled_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e4b8 = { _hs_type_void, 0, vs_cs_shoot_at_point_enabled_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e4cc = { _hs_type_void, 0, cs_cs_face_enabled_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e4e0 = { _hs_type_void, 0, vs_cs_face_enabled_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e4f4 = { _hs_type_void, 0, cs_cs_vehicle_speed_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e508 = { _hs_type_void, 0, vs_cs_vehicle_speed_evaluate, 0, 2, { _hs_type_ai, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e51c = { _hs_type_void, 0, cs_cs_vehicle_speed_instantaneous_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e530 = { _hs_type_void, 0, vs_cs_vehicle_speed_instantaneous_evaluate, 0, 2, { _hs_type_ai, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e544 = { _hs_type_void, 0, cs_cs_boost_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e558 = { _hs_type_void, 0, vs_cs_boost_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e56c = { _hs_type_void, 0, cs_cs_turn_sharpness_evaluate, 0, 2, { _hs_type_boolean, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e580 = { _hs_type_void, 0, vs_cs_turn_sharpness_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e598 = { _hs_type_void, 0, cs_cs_enable_pathfinding_failsafe_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e5ac = { _hs_type_void, 0, vs_cs_enable_pathfinding_failsafe_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e5c0 = { _hs_type_void, 0, cs_cs_set_pathfinding_radius_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e5d4 = { _hs_type_void, 0, vs_cs_set_pathfinding_radius_evaluate, 0, 2, { _hs_type_ai, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e5e8 = { _hs_type_void, 0, cs_cs_ignore_obstacles_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e5fc = { _hs_type_void, 0, vs_cs_ignore_obstacles_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e610 = { _hs_type_void, 0, cs_cs_approach_stop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e620 = { _hs_type_void, 0, vs_cs_approach_stop_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e634 = { _hs_type_void, 0, cs_cs_movement_mode_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e648 = { _hs_type_void, 0, vs_cs_movement_mode_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e65c = { _hs_type_void, 0, cs_cs_crouch_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e670 = { _hs_type_void, 0, vs_cs_crouch_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e684 = { _hs_type_void, 0, cs_cs_crouch2_evaluate, 0, 2, { _hs_type_boolean, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e698 = { _hs_type_void, 0, vs_cs_crouch2_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e6b0 = { _hs_type_void, 0, cs_cs_posture_flag_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e6c4 = { _hs_type_void, 0, vs_cs_posture_flag_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e6d8 = { _hs_type_void, 0, cs_cs_posture_set_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e6ec = { _hs_type_void, 0, vs_cs_posture_set_evaluate, 0, 3, { _hs_type_ai, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e704 = { _hs_type_void, 0, cs_cs_posture_exit_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e714 = { _hs_type_void, 0, vs_cs_posture_exit_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e728 = { _hs_type_void, 0, cs_cs_stow_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e738 = { _hs_type_void, 0, vs_cs_stow_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e74c = { _hs_type_void, 0, cs_cs_draw_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e75c = { _hs_type_void, 0, vs_cs_draw_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e770 = { _hs_type_void, 0, cs_cs_teleport_evaluate, 0, 2, { _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e784 = { _hs_type_void, 0, vs_cs_teleport_evaluate, 0, 3, { _hs_type_ai, _hs_type_point_reference, _hs_type_point_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e79c = { _hs_type_void, 0, cs_cs_stop_custom_animation_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e7ac = { _hs_type_void, 0, vs_cs_stop_custom_animation_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e7c0 = { _hs_type_void, 0, cs_cs_stop_sound_evaluate, 0, 1, { _hs_type_sound } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e7d4 = { _hs_type_void, 0, vs_cs_stop_sound_evaluate, 0, 2, { _hs_type_ai, _hs_type_sound } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e7e8 = { _hs_type_void, 0x100, cs_cs_player_melee_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e7fc = { _hs_type_void, 0, vs_cs_player_melee_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e814 = { _hs_type_void, 0x100, cs_cs_melee_direction_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e828 = { _hs_type_void, 0, vs_cs_melee_direction_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e840 = { _hs_type_void, 0x100, cs_cs_smash_direction_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e854 = { _hs_type_void, 0, vs_cs_smash_direction_evaluate, 0, 3, { _hs_type_ai, _hs_type_boolean, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e86c = { _hs_type_void, 0, director_script_camera_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e880 = { _hs_type_void, 0, scripted_camera_set_absolute_evaluate, 0, 2, { _hs_type_cutscene_camera_point, _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e894 = { _hs_type_void, 0, scripted_camera_set_evaluate, 0, 3, { _hs_type_cutscene_camera_point, _hs_type_short_integer, _hs_type_object } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e8ac = { _hs_type_void, 0, scripted_camera_set_animation_evaluate, 0, 2, { _hs_type_animation_graph, _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_2e8c0 = { _hs_type_void, 0, scripted_camera_set_animation_relative_object_evaluate, 0, 4, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_unit, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e8d8 = { _hs_type_void, 0, scripted_camera_set_animation_with_speed_evaluate, 0, 3, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2e8f0 = { _hs_type_void, 0, scripted_camera_set_animation_relative_with_speed_evaluate, 0, 5, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_unit, _hs_type_cutscene_flag, _hs_type_real } };
static const s_hs_function_definition_storage<6> k_hs_fn_2e90c = { _hs_type_void, 0, scripted_camera_set_animation_relative_with_looping_evaluate, 0, 6, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_unit, _hs_type_cutscene_flag, _hs_type_real, _hs_type_boolean } };
static const s_hs_function_definition_storage<7> k_hs_fn_2e928 = { _hs_type_void, 0, scripted_camera_set_animation_relative_fraction_evaluate, 0, 7, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_unit, _hs_type_cutscene_flag, _hs_type_real, _hs_type_boolean, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2e948 = { _hs_type_void, 0, hs_print_evaluate, 0, 5, { _hs_type_animation_graph, _hs_type_string_id, _hs_type_unit, _hs_type_cutscene_flag, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e964 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_cutscene_camera_point } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e978 = { _hs_type_void, 0, scripted_camera_set_first_person_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e98c = { _hs_type_void, 0, scripted_camera_set_cinematic_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_2e99c = { _hs_type_void, 0, scripted_camera_set_cinematic_scene_evaluate, 0, 3, { _hs_type_cinematic_scene_definition, _hs_type_long_integer, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e9b4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e9c8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2e9d8 = { _hs_type_short_integer, 0, scripted_camera_time_in_hs_ticks_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2e9e8 = { _hs_type_void, 0, scripted_camera_set_field_of_view_evaluate, 0, 2, { _hs_type_real, _hs_type_short_integer } };
static const s_hs_function_definition_storage<6> k_hs_fn_2e9fc = { _hs_type_void, 0, cinematic_camera_set_easing_in_evaluate, 0, 6, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ea18 = { _hs_type_void, 0, cinematic_camera_set_easing_out_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ea2c = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ea40 = { _hs_type_void, 0, scripted_camera_set_pan_evaluate, 0, 2, { _hs_type_cutscene_camera_point, _hs_type_short_integer } };
static const s_hs_function_definition_storage<7> k_hs_fn_2ea54 = { _hs_type_void, 0, scripted_camera_pan_evaluate, 0, 7, { _hs_type_cutscene_camera_point, _hs_type_cutscene_camera_point, _hs_type_short_integer, _hs_type_short_integer, _hs_type_real, _hs_type_short_integer, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ea74 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ea84 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ea94 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eaa8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eabc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ead0 = { _hs_type_game_difficulty, 0, game_difficulty_level_get_ignore_easy_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eae0 = { _hs_type_game_difficulty, 0, game_difficulty_level_get_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eaf0 = { _hs_type_short_integer, 0, game_insertion_point_get_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb00 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb14 = { _hs_type_void, 0, game_pvs_scripted_set_object_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb28 = { _hs_type_void, 0, game_pvs_scripted_set_camera_point_evaluate, 0, 1, { _hs_type_cutscene_camera_point } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb3c = { _hs_type_void, 0, game_pvs_scripted_clear_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb4c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb5c = { _hs_type_void, 0, player_control_unzoom_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb6c = { _hs_type_void, 0, player_input_enable_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb80 = { _hs_type_void, 0, player_input_mostly_inhibit_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eb94 = { _hs_type_void, 0, player_input_inhibit_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eba8 = { _hs_type_boolean, 0, player_flashlight_on_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ebb8 = { _hs_type_boolean, 0, player_active_camouflage_on_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ebc8 = { _hs_type_boolean, 0, scripted_player_control_set_camera_control_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ebdc = { _hs_type_void, 0, player_control_action_test_reset_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ebec = { _hs_type_boolean, 0, player_control_action_test_jump_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ebfc = { _hs_type_boolean, 0, player_control_action_test_primary_trigger_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec0c = { _hs_type_boolean, 0, player_control_action_test_grenade_trigger_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec1c = { _hs_type_boolean, 0, player_control_action_test_vision_trigger_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec2c = { _hs_type_boolean, 0, player_control_action_test_zoom_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec3c = { _hs_type_boolean, 0, player_control_action_test_rotate_weapons_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec4c = { _hs_type_boolean, 0, player_control_action_test_rotate_grenades_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec5c = { _hs_type_boolean, 0, player_control_action_test_melee_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec6c = { _hs_type_boolean, 0, player_control_action_test_action_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec7c = { _hs_type_boolean, 0, player_control_action_test_accept_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec8c = { _hs_type_boolean, 0, player_control_action_test_cancel_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ec9c = { _hs_type_boolean, 0, player_control_action_test_look_relative_up_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ecac = { _hs_type_boolean, 0, player_control_action_test_look_relative_down_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ecbc = { _hs_type_boolean, 0, player_control_action_test_look_relative_left_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eccc = { _hs_type_boolean, 0, player_control_action_test_look_relative_right_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ecdc = { _hs_type_boolean, 0, player_control_action_test_look_relative_all_directions_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ecec = { _hs_type_boolean, 0, player_control_action_test_move_relative_all_directions_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ecfc = { _hs_type_boolean, 0, player_control_action_test_cinematic_skip_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ed0c = { _hs_type_boolean, 0, player_control_action_test_start_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ed1c = { _hs_type_boolean, 0, player_control_action_test_back_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ed2c = { _hs_type_boolean, 0, player0_looking_up_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ed3c = { _hs_type_boolean, 0, player0_looking_down_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ed4c = { _hs_type_void, 0, player0_set_pitch_evaluate_hs, 0, 2, { _hs_type_real, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ed60 = { _hs_type_void, 0, player1_set_pitch_evaluate, 0, 2, { _hs_type_real, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ed74 = { _hs_type_void, 0, player2_set_pitch_evaluate, 0, 2, { _hs_type_real, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ed88 = { _hs_type_void, 0, player3_set_pitch_evaluate, 0, 2, { _hs_type_real, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ed9c = { _hs_type_void, 0, player_control_set_scripted_look_primary_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2edb0 = { _hs_type_void, 0, player_control_set_scripted_look_secondary_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2edc4 = { _hs_type_void, 0, player_control_clear_scripted_look_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2edd4 = { _hs_type_boolean, 0, player_control_action_test_lookstick_forward_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ede4 = { _hs_type_boolean, 0, player_control_action_test_lookstick_backward_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2edf4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee08 = { _hs_type_void, 0, main_reset_map_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee18 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee28 = { _hs_type_void, 0, main_switch_bsp_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee3c = { _hs_type_void, 0, main_switch_zone_set_evaluate, 0, 1, { _hs_type_zone_set } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee50 = { _hs_type_long_integer, 0, scenario_zone_set_index_get_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee60 = { _hs_type_long_integer, 0, scenario_current_zone_set_get_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ee70 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee84 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ee98 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eea8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<4> k_hs_fn_2eeb8 = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_short_integer, _hs_type_real, _hs_type_short_integer, _hs_type_short_integer } };
static const s_hs_function_definition_storage<5> k_hs_fn_2eed0 = { _hs_type_void, 0, main_noop_evaluate, 0, 5, { _hs_type_short_integer, _hs_type_long_integer, _hs_type_short_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eeec = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ef00 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ef10 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_short_integer, _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_2ef24 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_short_integer, _hs_type_string } };
static const s_hs_function_definition_storage<3> k_hs_fn_2ef38 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_short_integer, _hs_type_short_integer, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ef50 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ef64 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ef78 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ef8c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ef9c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2efac = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2efbc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2efd0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2efe4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2eff8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_game_difficulty } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f00c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f020 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f034 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f048 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f05c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f070 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f084 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f094 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2f0a8 = { _hs_type_void, 0, game_time_set_rate_scale_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f0c0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f0d0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f0e0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f0f0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f100 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f110 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f124 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f134 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f144 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f154 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f168 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f178 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f188 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f19c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f1b0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f1c4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f1d8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f1ec = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f200 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f214 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f228 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f23c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f250 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f264 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f274 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f288 = { _hs_type_void, 0, scripted_player_effect_screen_fade_in_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f2a0 = { _hs_type_void, 0, scripted_player_effect_screen_fade_out_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f2b8 = { _hs_type_void, 0, cinematic_start_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f2c8 = { _hs_type_void, 0, cinematic_stop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f2d8 = { _hs_type_void, 0, cinematic_skip_start_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f2e8 = { _hs_type_void, 0, cinematic_skip_stop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f2f8 = { _hs_type_void, 0, cinematic_show_letterbox_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f30c = { _hs_type_void, 0, cinematic_show_letterbox_immediate_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f320 = { _hs_type_void, 0, cinematic_set_title_evaluate, 0, 1, { _hs_type_cutscene_title } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f334 = { _hs_type_void, 0, cinematic_set_title_delayed_evaluate, 0, 2, { _hs_type_cutscene_title, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f348 = { _hs_type_void, 0, cinematic_scripting_suppress_bsp_object_creation_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f35c = { _hs_type_void, 0, hs_subtitle_evaluate, 0, 2, { _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f370 = { _hs_type_void, 0, cinematic_set_evaluate, 0, 1, { _hs_type_cinematic_definition } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f384 = { _hs_type_void, 0, cinematic_set_shot_evaluate, 0, 2, { _hs_type_cinematic_scene_definition, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f398 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f3a8 = { _hs_type_void, 0, cinematic_set_early_exit_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f3bc = { _hs_type_long_integer, 0, cinematic_get_early_exit_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f3cc = { _hs_type_void, 0, cinematic_set_active_camera_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f3e0 = { _hs_type_void, 0, cinematic_object_create_from_cinematic_scene_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f3f4 = { _hs_type_void, 0, director_setup_flying_camera_at_scenario_point_evaluate, 0, 2, { _hs_type_string, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f408 = { _hs_type_void, 0, cinematic_object_destroy_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f41c = { _hs_type_void, 0, cinematic_destroy_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f42c = { _hs_type_void, 0, cinematic_scene_start_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f440 = { _hs_type_void, 0, cinematic_reset_object_groups_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f450 = { _hs_type_void, 0, cinematic_apply_item_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f464 = { _hs_type_void, 0, cinematic_lighting_clear_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f474 = { _hs_type_void, 0, cinematic_object_attach_lighting_evaluate, 0, 4, { _hs_type_object, _hs_type_string_id, _hs_type_cinematic_lightprobe, _hs_type_cutscene_camera_point } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f48c = { _hs_type_void, 0, cinematic_lighting_clear_object_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f4a0 = { _hs_type_void, 0, cinematic_lighting_rebuild_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f4b0 = { _hs_type_object, 0, cinematic_object_get_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f4c4 = { _hs_type_unit, 0, cinematic_object_get_unit_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f4d8 = { _hs_type_scenery, 0, cinematic_object_get_scenery_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f4ec = { _hs_type_effect_scenery, 0, cinematic_object_get_effect_scenery_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f500 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f510 = { _hs_type_void, 0, camera_render_main_camera_to_texture_camera_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f524 = { _hs_type_cinematic_definition, 0, cinematic_tag_reference_get_cinematic_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f538 = { _hs_type_cinematic_scene_definition, 0, cinematic_tag_reference_get_scene_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f54c = { _hs_type_effect, 0, cinematic_tag_reference_get_effect_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f564 = { _hs_type_sound, 0, cinematic_tag_reference_get_dialogue_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f57c = { _hs_type_sound, 0, cinematic_tag_reference_get_music_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f594 = { _hs_type_looping_sound, 0, cinematic_tag_reference_get_music_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2f5ac = { _hs_type_animation_graph, 0, cinematic_tag_reference_get_scene_music_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2f5c4 = { _hs_type_boolean, 0, cinematic_tag_reference_test_scene_object_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f5dc = { _hs_type_void, 0, cinematic_screen_fade_out_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_short_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f5f4 = { _hs_type_void, 0, scripted_camera_set_animation_relative_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object_name } };
static const s_hs_function_definition_storage<3> k_hs_fn_2f60c = { _hs_type_void, 0, cinematic_object_create_from_scene_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<5> k_hs_fn_2f624 = { _hs_type_void, 0, cinematic_object_start_animation_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object, _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f640 = { _hs_type_void, 0, cinematic_scene_object_hide_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object } };
static const s_hs_function_definition_storage<5> k_hs_fn_2f658 = { _hs_type_void, 0, cinematic_start_effect_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f674 = { _hs_type_void, 0, cinematic_start_shot_sound_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<5> k_hs_fn_2f68c = { _hs_type_void, 0, cinematic_play_dialogue_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f6a8 = { _hs_type_void, 0, scripted_music_stop_all, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<7> k_hs_fn_2f6c0 = { _hs_type_void, 0, cinematic_scene_object_create_with_name_animation_evaluate, 0, 7, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object_name, _hs_type_object, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<6> k_hs_fn_2f6e0 = { _hs_type_void, 0, cinematic_scene_object_create_with_animation_evaluate, 0, 6, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<6> k_hs_fn_2f6fc = { _hs_type_void, 0, cinematic_scene_object_create_with_name_evaluate, 0, 6, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object_name, _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_2f718 = { _hs_type_void, 0, cinematic_scene_object_create_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_2f734 = { _hs_type_void, 0, cinematic_start_screen_effect_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f74c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f75c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f770 = { _hs_type_void, 0, game_won_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f780 = { _hs_type_void, 0, game_lost_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f794 = { _hs_type_void, 0, main_revert_map_scripting_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f7a4 = { _hs_type_boolean, 0, game_is_cooperative_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f7b4 = { _hs_type_boolean, 0, game_is_playtest_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f7c4 = { _hs_type_void, 0, game_can_use_flashlights_set_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f7d8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f7e8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f7f8 = { _hs_type_void, 0, game_set_map_completed_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f80c = { _hs_type_void, 0, game_clear_map_completed_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f820 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f834 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f848 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f85c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_2f86c = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_controller, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f884 = { _hs_type_boolean, 0, scripting_gamer_has_achievement_by_name_evaluate, 0, 2, { _hs_type_controller, _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_2f898 = { _hs_type_void, 0, scripting_grant_achievement_by_name_evaluate, 0, 2, { _hs_type_controller, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f8ac = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f8c0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f8d4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f8e8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f8fc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f910 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f924 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f938 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f94c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f960 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f974 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f988 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f99c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f9b0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f9c4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f9d8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2f9ec = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa00 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa14 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa28 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa3c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa50 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa64 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa78 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fa8c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2faa0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fab4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fac8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fadc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2faf0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb04 = { _hs_type_void, 0, main_load_core_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb14 = { _hs_type_void, 0, main_load_core_name_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb28 = { _hs_type_void, 0, main_save_core_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb38 = { _hs_type_void, 0, main_save_core_name_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb4c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb5c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb70 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb84 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fb98 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fbac = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fbc0 = { _hs_type_boolean, 0, game_safe_to_save_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fbd0 = { _hs_type_boolean, 0, game_safe_to_speak_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fbe0 = { _hs_type_boolean, 0, game_all_quiet_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fbf0 = { _hs_type_void, 0, game_save_safe_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fc00 = { _hs_type_void, 0, game_save_cancel_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fc10 = { _hs_type_void, 0, game_save_no_timeout_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fc20 = { _hs_type_void, 0, game_save_immediate_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fc30 = { _hs_type_boolean, 0, game_saving_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fc40 = { _hs_type_boolean, 0, game_state_reverted_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<8> k_hs_fn_2fc50 = { _hs_type_void, 0, main_noop_evaluate, 0, 8, { _hs_type_string, _hs_type_string, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fc70 = { _hs_type_void, 0, scripted_sound_predict_evaluate, 0, 1, { _hs_type_sound } };
static const s_hs_function_definition_storage<4> k_hs_fn_2fc84 = { _hs_type_void, 0, scripted_sound_trigger_evaluate, 0, 4, { _hs_type_sound, _hs_type_object, _hs_type_real, _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2fc9c = { _hs_type_void, 0, scripted_sound_new_evaluate, 0, 3, { _hs_type_sound, _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2fcb4 = { _hs_type_void, 0, scripted_sound_new_cutscene_evaluate, 0, 5, { _hs_type_sound, _hs_type_object, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_2fcd0 = { _hs_type_void, 0, scripted_sound_new_with_effect_evaluate, 0, 4, { _hs_type_sound, _hs_type_object, _hs_type_real, _hs_type_string_id } };
static const s_hs_function_definition_storage<5> k_hs_fn_2fce8 = { _hs_type_void, 0, scripted_sound_new_with_subtitle_evaluate, 0, 5, { _hs_type_sound, _hs_type_object, _hs_type_real, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fd04 = { _hs_type_long_integer, 0, scripted_sound_time_legacy_do_not_use_evaluate, 0, 1, { _hs_type_sound } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fd18 = { _hs_type_long_integer, 0, scripted_sound_time_explicit_hs_ticks_evaluate, 0, 2, { _hs_type_sound, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fd2c = { _hs_type_long_integer, 0, scripted_sound_language_time_explicit_hs_ticks_evaluate, 0, 1, { _hs_type_sound } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fd40 = { _hs_type_void, 0, scripted_sound_stop_evaluate, 0, 1, { _hs_type_sound } };
static const s_hs_function_definition_storage<3> k_hs_fn_2fd54 = { _hs_type_void, 0, scripted_sound_new_3d_evaluate, 0, 3, { _hs_type_sound, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fd6c = { _hs_type_void, 0, scripted_sound_mark_as_outro_evaluate, 0, 1, { _hs_type_sound } };
static const s_hs_function_definition_storage<3> k_hs_fn_2fd80 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_sound, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fd98 = { _hs_type_void, 0, scripted_foley_predict_evaluate, 0, 1, { _hs_type_looping_sound } };
static const s_hs_function_definition_storage<3> k_hs_fn_2fdac = { _hs_type_void, 0, scripted_looping_sound_start_evaluate, 0, 3, { _hs_type_looping_sound, _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fdc4 = { _hs_type_void, 0, scripted_looping_sound_stop_evaluate, 0, 1, { _hs_type_looping_sound } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fdd8 = { _hs_type_void, 0, scripted_looping_sound_stop_immediately_evaluate, 0, 1, { _hs_type_looping_sound } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fdec = { _hs_type_void, 0, scripted_looping_sound_set_scale_evaluate, 0, 2, { _hs_type_looping_sound, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fe00 = { _hs_type_void, 0, scripted_looping_sound_set_alternate_evaluate, 0, 2, { _hs_type_looping_sound, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2fe14 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fe24 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fe38 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fe4c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_2fe60 = { _hs_type_void, 0, scripting_sound_class_set_gain_evaluate, 0, 3, { _hs_type_string, _hs_type_real, _hs_type_short_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_2fe78 = { _hs_type_void, 0, scripting_sound_class_set_gain_db_evaluate, 0, 3, { _hs_type_string, _hs_type_real, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fe90 = { _hs_type_void, 0, scripting_sound_class_enable_ducker_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fea4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2feb8 = { _hs_type_void, 0, scripted_game_sound_player_effects_set_global_effect_evaluate, 0, 2, { _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fecc = { _hs_type_void, 0, scripted_game_sound_player_effects_set_global_effect_scale_evaluate, 0, 2, { _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<5> k_hs_fn_2fee0 = { _hs_type_void, 0, vehicle_set_auto_turret_evaluate, 0, 5, { _hs_type_vehicle, _hs_type_trigger_volume, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fefc = { _hs_type_void, 0, vehicle_hover_evaluate, 0, 2, { _hs_type_vehicle, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff10 = { _hs_type_long_integer, 0, vehicle_count_bipeds_killed_evaluate, 0, 1, { _hs_type_vehicle } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff24 = { _hs_type_void, 0, biped_ragdoll_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff38 = { _hs_type_void, 0, object_clamp_b4_short_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff4c = { _hs_type_void, 0, player_training_show_scripted_training_text_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff60 = { _hs_type_void, 0, player_training_set_scripted_training_text_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff74 = { _hs_type_void, 0, player_training_enable_scripted_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff88 = { _hs_type_void, 0, player_training_activate_flashlight_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ff98 = { _hs_type_void, 0, player_training_activate_crouch_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ffa8 = { _hs_type_void, 0, player_training_activate_stealth_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ffb8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_2ffc8 = { _hs_type_void, 0, player_training_activate_jump_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_2ffd8 = { _hs_type_void, 0, chud_add_scripted_navpoint_evaluate, 0, 3, { _hs_type_team, _hs_type_cutscene_flag, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_2fff0 = { _hs_type_void, 0, chud_remove_scripted_navpoint_evaluate, 0, 2, { _hs_type_team, _hs_type_cutscene_flag } };
static const s_hs_function_definition_storage<3> k_hs_fn_30004 = { _hs_type_void, 0, hs_print_evaluate, 0, 3, { _hs_type_object, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_3001c = { _hs_type_void, 0, chud_texture_cam_set_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30030 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30044 = { _hs_type_void, 0, chud_cinematic_start_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_30058 = { _hs_type_void, 0, chud_scripting_show_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_3006c = { _hs_type_void, 0, chud_scripting_show_weapon_stats_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30080 = { _hs_type_void, 0, chud_scripting_show_crosshair_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30094 = { _hs_type_void, 0, chud_scripting_show_shield_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_300a8 = { _hs_type_void, 0, chud_scripting_show_grenades_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_300bc = { _hs_type_void, 0, chud_scripting_show_messages_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_300d0 = { _hs_type_void, 0, chud_scripting_show_motion_sensor_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_300e4 = { _hs_type_void, 0, chud_scripting_show_spike_grenades_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_300f8 = { _hs_type_void, 0, chud_scripting_show_fire_grenades_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_3010c = { _hs_type_void, 0, chud_scripting_set_fade_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30120 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30130 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30144 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30158 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_3016c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3017c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3018c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_3019c = { _hs_type_void, 0, scripted_player_effect_set_translation_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_301b4 = { _hs_type_void, 0, scripted_player_effect_set_rotation_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_301cc = { _hs_type_void, 0, scripted_player_effect_set_rumble_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_301e0 = { _hs_type_void, 0, scripted_player_effect_start_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_301f4 = { _hs_type_void, 0, scripted_player_effect_stop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30208 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_3021c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30230 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_30240 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_short_integer, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30254 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30268 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_3027c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30290 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_302a0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_302b4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_302c8 = { _hs_type_void, 0, effect_render_set_camera_relative_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_302dc = { _hs_type_void, 0, effect_render_set_flag0_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_302f0 = { _hs_type_void, 0, effect_render_set_first_person_hidden_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30304 = { _hs_type_void, 0, effect_render_set_flag2_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30318 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30330 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_bitmap } };
static const s_hs_function_definition_storage<1> k_hs_fn_30344 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<8> k_hs_fn_30354 = { _hs_type_void, 0, main_noop_evaluate, 0, 8, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30374 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_30384 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_3039c = { _hs_type_boolean, 0, ai_scripting_pathfinding_generate_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_303ac = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_303c0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_303d0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_303e4 = { _hs_type_void, 0, player0_controller_set_look_invert_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_303f8 = { _hs_type_boolean, 0, player0_controller_get_look_invert_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30408 = { _hs_type_long_integer, 0, player_get_invalid_index_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_3041c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30430 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30444 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30458 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_3046c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30480 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_button_preset } };
static const s_hs_function_definition_storage<2> k_hs_fn_30494 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_joystick_preset } };
static const s_hs_function_definition_storage<2> k_hs_fn_304a8 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_304bc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_304d0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_304e4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_304f8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_3050c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_30520 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<5> k_hs_fn_30534 = { _hs_type_void, 0, main_noop_evaluate, 0, 5, { _hs_type_controller, _hs_type_long_integer, _hs_type_boolean, _hs_type_game_difficulty, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30550 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_player_color } };
static const s_hs_function_definition_storage<2> k_hs_fn_30564 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_player_color } };
static const s_hs_function_definition_storage<2> k_hs_fn_30578 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_player_color } };
static const s_hs_function_definition_storage<2> k_hs_fn_3058c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_player_color } };
static const s_hs_function_definition_storage<2> k_hs_fn_305a0 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_player_color } };
static const s_hs_function_definition_storage<2> k_hs_fn_305b4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_player_color } };
static const s_hs_function_definition_storage<2> k_hs_fn_305c8 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_player_character_type } };
static const s_hs_function_definition_storage<3> k_hs_fn_305dc = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_controller, _hs_type_short_integer, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_305f4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_voice_output_setting } };
static const s_hs_function_definition_storage<2> k_hs_fn_30608 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_voice_mask } };
static const s_hs_function_definition_storage<2> k_hs_fn_3061c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_subtitle_setting } };
static const s_hs_function_definition_storage<2> k_hs_fn_30630 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30644 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_controller } };
static const s_hs_function_definition_storage<1> k_hs_fn_30658 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_3066c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3067c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30690 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_306a4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_306b8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_306cc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_306e0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_306f4 = { _hs_type_void, 0, overlapped_task_toggle_debug_rendering_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30708 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_3071c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3072c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3073c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_3074c = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30764 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_3077c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_30790 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_307a4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_307b8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_307cc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_307e0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_307f0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_30800 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30818 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30830 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30848 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30860 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30878 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30890 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_308a8 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_308c0 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_308d8 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_308f0 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30908 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30920 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30938 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30950 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_30968 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_string_id, _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30980 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30994 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_309a8 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_309bc = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_309d0 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_309e4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_309f8 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_30a0c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30a20 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30a34 = { _hs_type_void, 0, closed_caption_enable_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30a48 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30a5c = { _hs_type_void, 0, user_interface_objectives_clear_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30a6c = { _hs_type_void, 0, user_interface_primary_objectives_show_up_to_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30a80 = { _hs_type_void, 0, user_interface_primary_objectives_finish_up_to_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30a94 = { _hs_type_void, 0, user_interface_secondary_objective_show_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30aa8 = { _hs_type_void, 0, user_interface_secondary_objective_finish_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30abc = { _hs_type_void, 0, user_interface_secondary_objective_make_unavailable_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30ad0 = { _hs_type_void, 0, input_feedback_suppress_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30ae4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30af8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30b08 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30b18 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30b2c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30b40 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30b54 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30b68 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30b78 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_30b88 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_30b9c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_30bb0 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_30bc4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_30bd8 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_boolean, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_30bec = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_boolean, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c00 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c14 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c28 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c3c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c50 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c64 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c78 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c8c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30c9c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30cac = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30cbc = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30ccc = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30cdc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30cf0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d04 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d18 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d2c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d40 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d54 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d64 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d74 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d88 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30d9c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30db0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_event } };
static const s_hs_function_definition_storage<1> k_hs_fn_30dc4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_event } };
static const s_hs_function_definition_storage<1> k_hs_fn_30dd8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_event } };
static const s_hs_function_definition_storage<2> k_hs_fn_30dec = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_event } };
static const s_hs_function_definition_storage<2> k_hs_fn_30e00 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_event } };
static const s_hs_function_definition_storage<2> k_hs_fn_30e14 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_event } };
static const s_hs_function_definition_storage<2> k_hs_fn_30e28 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_event } };
static const s_hs_function_definition_storage<2> k_hs_fn_30e3c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_event } };
static const s_hs_function_definition_storage<2> k_hs_fn_30e50 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_event } };
static const s_hs_function_definition_storage<1> k_hs_fn_30e64 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30e78 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30e8c = { _hs_type_void, 0, bink_play_by_index_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30ea0 = { _hs_type_void, 0, bink_play_evaluate, 0, 1, { _hs_type_bink_definition } };
static const s_hs_function_definition_storage<1> k_hs_fn_30eb4 = { _hs_type_void, 0, bink_play_credits_skippable_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30ec4 = { _hs_type_long_integer, 0, bink_playback_time_left_hs_ticks_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30ed4 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_30ee8 = { _hs_type_void, 0, hs_print_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_30efc = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f10 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f24 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f38 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f48 = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f5c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f6c = { _hs_type_void, 0, hs_print_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f80 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30f90 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_30fa4 = { _hs_type_void, 0, main_noop_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_short_integer, _hs_type_short_integer, _hs_type_short_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<6> k_hs_fn_30fc0 = { _hs_type_void, 0, main_noop_evaluate, 0, 6, { _hs_type_long_integer, _hs_type_short_integer, _hs_type_short_integer, _hs_type_short_integer, _hs_type_long_integer, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_30fdc = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_30fec = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31000 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31010 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_31020 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_31034 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31048 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31058 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_3106c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_31080 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_31094 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_310ac = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<5> k_hs_fn_310c4 = { _hs_type_void, 0, main_noop_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<5> k_hs_fn_310e0 = { _hs_type_void, 0, main_noop_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_string_id, _hs_type_string_id, _hs_type_string } };
static const s_hs_function_definition_storage<4> k_hs_fn_310fc = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_string_id, _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_31114 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_3112c = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31140 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31154 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31168 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_3117c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<3> k_hs_fn_31190 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_311a8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_311b8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_311c8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_311d8 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_311ec = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31200 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31210 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31224 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31238 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31248 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31258 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_3126c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_31280 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_31294 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_312a8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_312b8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_312cc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_312e0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_312f4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31308 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_3131c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_31330 = { _hs_type_object_list, 0, object_list_children_by_definition_evaluate, 0, 2, { _hs_type_object, _hs_type_object_definition } };
static const s_hs_function_definition_storage<2> k_hs_fn_31344 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31358 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<3> k_hs_fn_3136c = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31384 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31398 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_313ac = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_313c0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_313d0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_313e0 = { _hs_type_long_integer, 0, hs_interpolator_start_evaluate, 0, 3, { _hs_type_string_id, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_313f8 = { _hs_type_long_integer, 0, hs_interpolator_start_smooth_evaluate, 0, 3, { _hs_type_string_id, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31410 = { _hs_type_long_integer, 0, hs_interpolator_stop_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_31424 = { _hs_type_long_integer, 0, hs_interpolator_restart_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_31438 = { _hs_type_boolean, 0, hs_interpolator_is_active_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_3144c = { _hs_type_boolean, 0, hs_interpolator_is_finished_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<2> k_hs_fn_31460 = { _hs_type_long_integer, 0, hs_interpolator_set_current_value_evaluate, 0, 2, { _hs_type_string_id, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_31474 = { _hs_type_real, 0, hs_interpolator_get_current_value_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_31488 = { _hs_type_real, 0, hs_interpolator_get_start_value_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_3149c = { _hs_type_real, 0, hs_interpolator_get_final_value_evaluate, 0, 2, { _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_314b0 = { _hs_type_real, 0, hs_interpolator_get_current_phase_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_314c4 = { _hs_type_real, 0, hs_interpolator_get_current_time_fraction_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_314d8 = { _hs_type_real, 0, hs_interpolator_get_start_time_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_314ec = { _hs_type_real, 0, hs_interpolator_get_final_time_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<3> k_hs_fn_31500 = { _hs_type_real, 0, hs_interpolator_evaluate_at_evaluate, 0, 3, { _hs_type_string_id, _hs_type_real, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_31518 = { _hs_type_real, 0, hs_interpolator_evaluate_at_time_fraction_evaluate, 0, 3, { _hs_type_string_id, _hs_type_real, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_31530 = { _hs_type_real, 0, hs_interpolator_evaluate_at_time_evaluate, 0, 3, { _hs_type_string_id, _hs_type_real, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_31548 = { _hs_type_real, 0, hs_interpolator_evaluate_at_time_delta_evaluate, 0, 3, { _hs_type_string_id, _hs_type_real, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31560 = { _hs_type_void, 0, hs_interpolator_stop_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31570 = { _hs_type_void, 0, hs_interpolator_restart_all_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31580 = { _hs_type_void, 0, hs_interpolator_flip_last_interpolator_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31590 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_315a4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_315b4 = { _hs_type_void, 0, cinematic_create_and_attach_players_weapon_evaluate, 0, 3, { _hs_type_object, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<4> k_hs_fn_315cc = { _hs_type_void, 0, cinematic_move_attached_objects_evaluate, 0, 4, { _hs_type_object, _hs_type_string_id, _hs_type_string_id, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_315e4 = { _hs_type_void, 0, vehicle_enable_ghost_effects_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<6> k_hs_fn_315f8 = { _hs_type_void, 0, scripting_game_sound_set_global_environment_evaluate, 0, 6, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_long_integer, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31614 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31624 = { _hs_type_void, 0, game_save_cinematic_skip_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31634 = { _hs_type_void, 0, cinematic_outro_start_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31644 = { _hs_type_void, 0, scripting_game_sound_enable_ambience_details_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31658 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_3166c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31680 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31694 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_316a8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_316bc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_316d0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_316e4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_316f8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_3170c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31720 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31734 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31748 = { _hs_type_void, 0, observer_block_for_one_frame_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31758 = { _hs_type_void, 0, scripting_game_sound_suppress_ambience_update_on_revert_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31768 = { _hs_type_void, 0, render_enable_camera_fx_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<5> k_hs_fn_3177c = { _hs_type_void, 0, render_set_exposure_full_evaluate, 0, 5, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_31798 = { _hs_type_void, 0, render_set_exposure_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_317ac = { _hs_type_void, 0, render_animate_exposure_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_317c0 = { _hs_type_void, 0, render_set_exposure_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_317d4 = { _hs_type_void, 0, render_autoexposure_instant_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_317e8 = { _hs_type_void, 0, render_set_exposure_scale_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_317fc = { _hs_type_void, 0, render_enable_depth_of_field_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_31810 = { _hs_type_void, 0, render_animate_depth_of_field_evaluate, 0, 4, { _hs_type_real, _hs_type_real, _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31828 = { _hs_type_void, 0, render_set_depth_of_field_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_3183c = { _hs_type_void, 0, render_animate_depth_of_field_blur_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31850 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31860 = { _hs_type_void, 0, hs_disable_cinematic_lightmap_shadow_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31870 = { _hs_type_void, 0, hs_enable_cinematic_lightmap_shadow_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_31880 = { _hs_type_void, 0, hs_print_evaluate, 0, 2, { _hs_type_animation_graph, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_31894 = { _hs_type_object_list, 0, game_engine_players_by_team_evaluate, 0, 1, { _hs_type_mp_team } };
static const s_hs_function_definition_storage<1> k_hs_fn_318a8 = { _hs_type_long_integer, 0, game_engine_active_player_count_by_team_evaluate, 0, 1, { _hs_type_mp_team } };
static const s_hs_function_definition_storage<1> k_hs_fn_318bc = { _hs_type_void, 0, game_engine_queue_global_event_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_318cc = { _hs_type_void, 0, game_engine_game_won_evaluate, 0, 1, { _hs_type_mp_team } };
static const s_hs_function_definition_storage<1> k_hs_fn_318e0 = { _hs_type_void, 0, game_engine_respawn_override_timers_evaluate, 0, 1, { _hs_type_mp_team } };
static const s_hs_function_definition_storage<2> k_hs_fn_318f4 = { _hs_type_void, 0, game_engine_ai_scripting_allegiance_evaluate, 0, 2, { _hs_type_team, _hs_type_mp_team } };
static const s_hs_function_definition_storage<2> k_hs_fn_31908 = { _hs_type_void, 0, game_engine_mp_team_allegiance_evaluate, 0, 2, { _hs_type_mp_team, _hs_type_mp_team } };
static const s_hs_function_definition_storage<1> k_hs_fn_3191c = { _hs_type_boolean, 0, game_engine_in_round_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3192c = { _hs_type_void, 0, object_list_count_not_dead_evaluate, 0, 1, { _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31940 = { _hs_type_void, 0, hs_reset_scripts, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31950 = { _hs_type_void, 0, ai_scripting_place_multiplayer_cinematic_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<2> k_hs_fn_31964 = { _hs_type_void, 0, ai_scripting_place2_multiplayer_cinematic_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31978 = { _hs_type_void, 0, ai_scripting_kill_multiplayer_cinematic_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_3198c = { _hs_type_void, 0, ai_scripting_kill_silent_multiplayer_cinematic_evaluate, 0, 1, { _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_319a0 = { _hs_type_void, 0, hs_object_create_multiplayer_cinematic_evaluate, 0, 1, { _hs_type_object_name } };
static const s_hs_function_definition_storage<1> k_hs_fn_319b4 = { _hs_type_void, 0, hs_object_create_clone_multiplayer_cinematic_evaluate, 0, 1, { _hs_type_object_name } };
static const s_hs_function_definition_storage<1> k_hs_fn_319c8 = { _hs_type_void, 0, hs_object_create_anew_multiplayer_cinematic_evaluate, 0, 1, { _hs_type_object_name } };
static const s_hs_function_definition_storage<1> k_hs_fn_319dc = { _hs_type_void, 0, hs_object_destroy_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_319f0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_31a04 = { _hs_type_void, 0, game_engine_give_object_ownership_to_team_evaluate, 0, 2, { _hs_type_object, _hs_type_mp_team } };
static const s_hs_function_definition_storage<2> k_hs_fn_31a18 = { _hs_type_void, 0, game_engine_give_object_ownership_to_team_evaluate, 0, 2, { _hs_type_object, _hs_type_mp_team } };
static const s_hs_function_definition_storage<1> k_hs_fn_31a2c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31a40 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_31a50 = { _hs_type_void, 0, director_set_camera_third_person_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31a64 = { _hs_type_boolean, 0, director_get_camera_third_person_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31a78 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31a8c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31aa0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ab4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_31ac8 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_31adc = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_controller, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31af0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31b00 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31b14 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31b28 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31b3c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_31b50 = { _hs_type_boolean, 0, mover_scripting_set_program_evaluate, 0, 2, { _hs_type_object, _hs_type_short_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_31b64 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31b78 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31b8c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ba0 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31bb0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31bc4 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31bd8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31bec = { _hs_type_void, 0, predict_bink_movie_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31c00 = { _hs_type_void, 0, bink_play_index_raw_evaluate, 0, 1, { _hs_type_bink_definition } };
static const s_hs_function_definition_storage<1> k_hs_fn_31c14 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_31c24 = { _hs_type_void, 0, hs_director_set_camera_mode_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_31c38 = { _hs_type_void, 0, director_setup_flying_camera_at_camera_point_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_cutscene_camera_point } };
static const s_hs_function_definition_storage<1> k_hs_fn_31c4c = { _hs_type_long_integer, 0, game_coop_player_count_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31c5c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_31c70 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31c80 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31c94 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<3> k_hs_fn_31ca8 = { _hs_type_void, 0, object_recycling_system_add_volume_evaluate, 0, 3, { _hs_type_trigger_volume, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31cc0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31cd4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ce4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31cf4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d04 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d18 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d2c = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d3c = { _hs_type_long_integer, 0, game_time_get_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d4c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d60 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d70 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d84 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31d98 = { _hs_type_boolean, 0, runtime_platform_on_target_platform_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31da8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31dbc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<2> k_hs_fn_31dd0 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31de4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31df4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e04 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e14 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e24 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e34 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e48 = { _hs_type_void, 0, saved_film_set_playback_game_speed_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e5c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e70 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e80 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_designer_zone } };
static const s_hs_function_definition_storage<1> k_hs_fn_31e94 = { _hs_type_void, 0, main_activate_designer_zone_evaluate, 0, 1, { _hs_type_designer_zone } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ea8 = { _hs_type_void, 0, main_deactivate_designer_zone_evaluate, 0, 1, { _hs_type_designer_zone } };
static const s_hs_function_definition_storage<2> k_hs_fn_31ebc = { _hs_type_void, 0, object_set_always_active_evaluate, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ed0 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ee4 = { _hs_type_boolean, 0, scenario_active_zone_is_tag_available_evaluate, 0, 1, { _hs_type_any_tag_not_resolving } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ef8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f0c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f20 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_31f30 = { _hs_type_void, 0, object_set_invalid_for_recycling_evaluate_hs, 0, 2, { _hs_type_object, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f44 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f58 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f68 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f78 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f88 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_31f9c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_31fb0 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31fc4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_31fd4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_31fe4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_31ff8 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_3200c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_32020 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_32034 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_32044 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_32058 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_3206c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_32080 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<3> k_hs_fn_32094 = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_controller, _hs_type_string, _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_320ac = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_controller, _hs_type_string, _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_320c4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_320d4 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<6> k_hs_fn_320e4 = { _hs_type_void, 0, main_noop_evaluate, 0, 6, { _hs_type_long_integer, _hs_type_real, _hs_type_real, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<5> k_hs_fn_32100 = { _hs_type_void, 0, main_noop_evaluate, 0, 5, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_3211c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_32130 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_string } };
static const s_hs_function_definition_storage<1> k_hs_fn_32144 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_32158 = { _hs_type_void, 0, scripted_looping_sound_start_with_effect_evaluate, 0, 4, { _hs_type_looping_sound, _hs_type_object, _hs_type_real, _hs_type_string_id } };
static const s_hs_function_definition_storage<1> k_hs_fn_32170 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32184 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<3> k_hs_fn_32194 = { _hs_type_void, 0, game_tuning_set_value_evaluate, 0, 3, { _hs_type_string, _hs_type_long_integer, _hs_type_real } };
static const s_hs_function_definition_storage<2> k_hs_fn_321ac = { _hs_type_real, 0, game_tuning_get_value_evaluate, 0, 2, { _hs_type_string, _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_321c0 = { _hs_type_void, 0, sound_set_voice_gain_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_321d4 = { _hs_type_void, 0, main_activate_cinematic_zone_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_321e8 = { _hs_type_void, 0, main_enable_cinematic_zone_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_321fc = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_any_tag } };
static const s_hs_function_definition_storage<1> k_hs_fn_32210 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_any_tag } };
static const s_hs_function_definition_storage<1> k_hs_fn_32224 = { _hs_type_long_integer, 0, render_get_state_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_32234 = { _hs_type_void, 0, unit_scripting_set_component_flag_8_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32248 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_32258 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_any_tag } };
static const s_hs_function_definition_storage<1> k_hs_fn_3226c = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<4> k_hs_fn_32280 = { _hs_type_boolean, 0, first_person_weapon_set_custom_animation_evaluate, 0, 4, { _hs_type_unit, _hs_type_animation_graph, _hs_type_string_id, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32298 = { _hs_type_boolean, 0, first_person_weapon_has_custom_animation_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_322ac = { _hs_type_void, 0, first_person_weapon_clear_custom_animation_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_322c0 = { _hs_type_void, 0, main_set_active_zone_set_evaluate, 0, 1, { _hs_type_zone_set } };
static const s_hs_function_definition_storage<1> k_hs_fn_322d4 = { _hs_type_void, 0, main_disable_cinematic_zone_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_322e8 = { _hs_type_void, 0, unit_dodge_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_322fc = { _hs_type_void, 0, player_control_fade_out_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_32310 = { _hs_type_void, 0, player_control_fade_in_evaluate, 0, 1, { _hs_type_real } };
static const s_hs_function_definition_storage<3> k_hs_fn_32324 = { _hs_type_void, 0, player_control_lock_gaze_evaluate, 0, 3, { _hs_type_unit, _hs_type_point_reference, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_3233c = { _hs_type_void, 0, player_control_unlock_gaze_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<2> k_hs_fn_32350 = { _hs_type_void, 0, player_control_set_fade_evaluate, 0, 2, { _hs_type_real, _hs_type_real } };
static const s_hs_function_definition_storage<1> k_hs_fn_32364 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_32374 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32388 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_32398 = { _hs_type_bink_definition, 0, cinematic_get_tag_field_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<4> k_hs_fn_323ac = { _hs_type_void, 0, main_noop_evaluate, 0, 4, { _hs_type_long_integer, _hs_type_long_integer, _hs_type_long_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_323c4 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_long_integer, _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_323d8 = { _hs_type_void, 0, unit_set_animation_speed_evaluate, 0, 2, { _hs_type_object, _hs_type_real } };
static const s_hs_function_definition_storage<4> k_hs_fn_323ec = { _hs_type_void, 0, scenery_animation_start_at_frame_loop_evaluate, 0, 4, { _hs_type_scenery, _hs_type_animation_graph, _hs_type_string_id, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_32404 = { _hs_type_void, 0, game_set_coop_player_mapping_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32418 = { _hs_type_void, 0, chud_set_navpoints_active_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_3242c = { _hs_type_cinematic_scene_definition, 0, chud_get_cutscene_flag_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_32440 = { _hs_type_void, 0, main_noop_evaluate, 0, 2, { _hs_type_boolean, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32454 = { _hs_type_void, 0, font_cache_disable_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_32464 = { _hs_type_void, 0, biped_set_flag13_evaluate, 0, 2, { _hs_type_unit, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32478 = { _hs_type_void, 0, cutscene_title_show_evaluate, 0, 1, { _hs_type_cutscene_title } };
static const s_hs_function_definition_storage<1> k_hs_fn_3248c = { _hs_type_boolean, 0, player_input_get_flag_d8_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3249c = { _hs_type_boolean, 0, terminal_is_accessed_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_324b0 = { _hs_type_boolean, 0, terminal_is_read_evaluate, 0, 1, { _hs_type_object } };
static const s_hs_function_definition_storage<1> k_hs_fn_324c4 = { _hs_type_weapon, 0, unit_get_current_weapon_evaluate, 0, 1, { _hs_type_unit } };
static const s_hs_function_definition_storage<1> k_hs_fn_324d8 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_324e8 = { _hs_type_animation_graph, 0, game_pvs_test_cluster_evaluate, 0, 1, { _hs_type_animation_budget_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_324fc = { _hs_type_void, 0, game_unlock_maps_after_won_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_3250c = { _hs_type_looping_sound, 0, game_pvs_test_cluster_evaluate, 0, 1, { _hs_type_looping_sound_budget_reference } };
static const s_hs_function_definition_storage<1> k_hs_fn_32520 = { _hs_type_void, 0, player_input_set_flag78_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32534 = { _hs_type_void, 0, chud_dispose_cinematic_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_32544 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_32554 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_32564 = { _hs_type_void, 0, cinematic_reset_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<2> k_hs_fn_32574 = { _hs_type_void, 0, ai_migrate_evaluate, 0, 2, { _hs_type_ai, _hs_type_ai } };
static const s_hs_function_definition_storage<1> k_hs_fn_32588 = { _hs_type_void, 0, effect_render_enable_evaluate, 0, 1, { _hs_type_boolean } };
static const s_hs_function_definition_storage<2> k_hs_fn_3259c = { _hs_type_void, 0, ai_set_avoidance_disabled_evaluate, 0, 2, { _hs_type_ai, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_325b0 = { _hs_type_void, 0, main_enable_cinematic_zone_evaluate, 0, 1, { _hs_type_long_integer } };
static const s_hs_function_definition_storage<2> k_hs_fn_325c4 = { _hs_type_void, 0, ai_set_erase_time_evaluate, 0, 2, { _hs_type_ai, _hs_type_short_integer } };
static const s_hs_function_definition_storage<1> k_hs_fn_325d8 = { _hs_type_void, 0, bink_stop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_325e8 = { _hs_type_void, 0, bink_play_credits_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_325f8 = { _hs_type_sound, 0, game_pvs_test_cluster_evaluate, 0, 1, { _hs_type_sound_budget_reference } };
static const s_hs_function_definition_storage<3> k_hs_fn_3260c = { _hs_type_void, 0, main_noop_evaluate, 0, 3, { _hs_type_controller, _hs_type_short_integer, _hs_type_boolean } };
static const s_hs_function_definition_storage<1> k_hs_fn_32624 = { _hs_type_void, 0, main_noop_evaluate, 0, 0, { 0 } };
static const s_hs_function_definition_storage<1> k_hs_fn_32634 = { _hs_type_void, 0, main_noop_evaluate, 0, 1, { _hs_type_boolean } };

const hs_function_definition *hs_function_table[] = {
    (const hs_function_definition *)&k_hs_fn_2b35c, (const hs_function_definition *)&k_hs_fn_2b36c, (const hs_function_definition *)&k_hs_fn_2b37c,
    (const hs_function_definition *)&k_hs_fn_2b38c, (const hs_function_definition *)&k_hs_fn_2b39c, (const hs_function_definition *)&k_hs_fn_2b3ac,
    (const hs_function_definition *)&k_hs_fn_2b3bc, (const hs_function_definition *)&k_hs_fn_2b3cc, (const hs_function_definition *)&k_hs_fn_2b3dc,
    (const hs_function_definition *)&k_hs_fn_2b3ec, (const hs_function_definition *)&k_hs_fn_2b3fc, (const hs_function_definition *)&k_hs_fn_2b40c,
    (const hs_function_definition *)&k_hs_fn_2b41c, (const hs_function_definition *)&k_hs_fn_2b42c, (const hs_function_definition *)&k_hs_fn_2b43c,
    (const hs_function_definition *)&k_hs_fn_2b44c, (const hs_function_definition *)&k_hs_fn_2b45c, (const hs_function_definition *)&k_hs_fn_2b46c,
    (const hs_function_definition *)&k_hs_fn_2b47c, (const hs_function_definition *)&k_hs_fn_2b48c, (const hs_function_definition *)&k_hs_fn_2b49c,
    (const hs_function_definition *)&k_hs_fn_2b4ac, (const hs_function_definition *)&k_hs_fn_2b4bc, (const hs_function_definition *)&k_hs_fn_2b4cc,
    (const hs_function_definition *)&k_hs_fn_2b4dc, (const hs_function_definition *)&k_hs_fn_2b2b4, (const hs_function_definition *)&k_hs_fn_2b4ec,
    (const hs_function_definition *)&k_hs_fn_2b504, (const hs_function_definition *)&k_hs_fn_2b518, (const hs_function_definition *)&k_hs_fn_2b52c,
    (const hs_function_definition *)&k_hs_fn_2b540, (const hs_function_definition *)&k_hs_fn_2b554, (const hs_function_definition *)&k_hs_fn_2b568,
    (const hs_function_definition *)&k_hs_fn_2b57c, (const hs_function_definition *)&k_hs_fn_2b590, (const hs_function_definition *)&k_hs_fn_2b5a0,
    (const hs_function_definition *)&k_hs_fn_2b5b0, (const hs_function_definition *)&k_hs_fn_2b5c4, (const hs_function_definition *)&k_hs_fn_2b5d8,
    (const hs_function_definition *)&k_hs_fn_2b5ec, (const hs_function_definition *)&k_hs_fn_2b5fc, (const hs_function_definition *)&k_hs_fn_2b610,
    (const hs_function_definition *)&k_hs_fn_2b624, (const hs_function_definition *)&k_hs_fn_2b638, (const hs_function_definition *)&k_hs_fn_2b64c,
    (const hs_function_definition *)&k_hs_fn_2b660, (const hs_function_definition *)&k_hs_fn_2b674, (const hs_function_definition *)&k_hs_fn_2b688,
    (const hs_function_definition *)&k_hs_fn_2b69c, (const hs_function_definition *)&k_hs_fn_2b6b0, (const hs_function_definition *)&k_hs_fn_2b6c4,
    (const hs_function_definition *)&k_hs_fn_2b6d8, (const hs_function_definition *)&k_hs_fn_2b6ec, (const hs_function_definition *)&k_hs_fn_2b700,
    (const hs_function_definition *)&k_hs_fn_2b714, (const hs_function_definition *)&k_hs_fn_2b728, (const hs_function_definition *)&k_hs_fn_2b73c,
    (const hs_function_definition *)&k_hs_fn_2b750, (const hs_function_definition *)&k_hs_fn_2b768, (const hs_function_definition *)&k_hs_fn_2b77c,
    (const hs_function_definition *)&k_hs_fn_2b790, (const hs_function_definition *)&k_hs_fn_2b7a4, (const hs_function_definition *)&k_hs_fn_2b7b8,
    (const hs_function_definition *)&k_hs_fn_2b7d0, (const hs_function_definition *)&k_hs_fn_2b7e8, (const hs_function_definition *)&k_hs_fn_2b7fc,
    (const hs_function_definition *)&k_hs_fn_2b810, (const hs_function_definition *)&k_hs_fn_2b824, (const hs_function_definition *)&k_hs_fn_2b838,
    (const hs_function_definition *)&k_hs_fn_2b84c, (const hs_function_definition *)&k_hs_fn_2b860, (const hs_function_definition *)&k_hs_fn_2b874,
    (const hs_function_definition *)&k_hs_fn_2b888, (const hs_function_definition *)&k_hs_fn_2b89c, (const hs_function_definition *)&k_hs_fn_2b8b0,
    (const hs_function_definition *)&k_hs_fn_2b8c4, (const hs_function_definition *)&k_hs_fn_2b8d8, (const hs_function_definition *)&k_hs_fn_2b8e8,
    (const hs_function_definition *)&k_hs_fn_2b8fc, (const hs_function_definition *)&k_hs_fn_2b910, (const hs_function_definition *)&k_hs_fn_2b924,
    (const hs_function_definition *)&k_hs_fn_2b938, (const hs_function_definition *)&k_hs_fn_2b94c, (const hs_function_definition *)&k_hs_fn_2b960,
    (const hs_function_definition *)&k_hs_fn_2b974, (const hs_function_definition *)&k_hs_fn_2b98c, (const hs_function_definition *)&k_hs_fn_2b9a0,
    (const hs_function_definition *)&k_hs_fn_2b9b4, (const hs_function_definition *)&k_hs_fn_2b9c8, (const hs_function_definition *)&k_hs_fn_2b9dc,
    (const hs_function_definition *)&k_hs_fn_2b9f0, (const hs_function_definition *)&k_hs_fn_2ba04, (const hs_function_definition *)&k_hs_fn_2ba18,
    (const hs_function_definition *)&k_hs_fn_2ba28, (const hs_function_definition *)&k_hs_fn_2ba3c, (const hs_function_definition *)&k_hs_fn_2ba50,
    (const hs_function_definition *)&k_hs_fn_2ba68, (const hs_function_definition *)&k_hs_fn_2ba7c, (const hs_function_definition *)&k_hs_fn_2ba90,
    (const hs_function_definition *)&k_hs_fn_2baa8, (const hs_function_definition *)&k_hs_fn_2babc, (const hs_function_definition *)&k_hs_fn_2bad0,
    (const hs_function_definition *)&k_hs_fn_2bae8, (const hs_function_definition *)&k_hs_fn_2bafc, (const hs_function_definition *)&k_hs_fn_2bb10,
    (const hs_function_definition *)&k_hs_fn_2bb24, (const hs_function_definition *)&k_hs_fn_2bb3c, (const hs_function_definition *)&k_hs_fn_2bb50,
    (const hs_function_definition *)&k_hs_fn_2bb64, (const hs_function_definition *)&k_hs_fn_2bb78, (const hs_function_definition *)&k_hs_fn_2bb8c,
    (const hs_function_definition *)&k_hs_fn_2bba4, (const hs_function_definition *)&k_hs_fn_2bbb8, (const hs_function_definition *)&k_hs_fn_2bbcc,
    (const hs_function_definition *)&k_hs_fn_2bbdc, (const hs_function_definition *)&k_hs_fn_2bbec, (const hs_function_definition *)&k_hs_fn_2bbfc,
    (const hs_function_definition *)&k_hs_fn_2bc10, (const hs_function_definition *)&k_hs_fn_2bc24, (const hs_function_definition *)&k_hs_fn_2bc38,
    (const hs_function_definition *)&k_hs_fn_2bc4c, (const hs_function_definition *)&k_hs_fn_2bc60, (const hs_function_definition *)&k_hs_fn_2bc74,
    (const hs_function_definition *)&k_hs_fn_2bc88, (const hs_function_definition *)&k_hs_fn_2bc9c, (const hs_function_definition *)&k_hs_fn_2bcb0,
    (const hs_function_definition *)&k_hs_fn_2bcc4, (const hs_function_definition *)&k_hs_fn_2bcd8, (const hs_function_definition *)&k_hs_fn_2bcec,
    (const hs_function_definition *)&k_hs_fn_2bd00, (const hs_function_definition *)&k_hs_fn_2bd14, (const hs_function_definition *)&k_hs_fn_2bd28,
    (const hs_function_definition *)&k_hs_fn_2bd3c, (const hs_function_definition *)&k_hs_fn_2bd50, (const hs_function_definition *)&k_hs_fn_2bd68,
    (const hs_function_definition *)&k_hs_fn_2bd80, (const hs_function_definition *)&k_hs_fn_2bd98, (const hs_function_definition *)&k_hs_fn_2bdb0,
    (const hs_function_definition *)&k_hs_fn_2bdc4, (const hs_function_definition *)&k_hs_fn_2bdd8, (const hs_function_definition *)&k_hs_fn_2bde8,
    (const hs_function_definition *)&k_hs_fn_2be00, (const hs_function_definition *)&k_hs_fn_2be14, (const hs_function_definition *)&k_hs_fn_2be28,
    (const hs_function_definition *)&k_hs_fn_2be38, (const hs_function_definition *)&k_hs_fn_2be48, (const hs_function_definition *)&k_hs_fn_2be5c,
    (const hs_function_definition *)&k_hs_fn_2be6c, (const hs_function_definition *)&k_hs_fn_2be80, (const hs_function_definition *)&k_hs_fn_2be94,
    (const hs_function_definition *)&k_hs_fn_2bea4, (const hs_function_definition *)&k_hs_fn_2beb8, (const hs_function_definition *)&k_hs_fn_2bed0,
    (const hs_function_definition *)&k_hs_fn_2bee4, (const hs_function_definition *)&k_hs_fn_2bef4, (const hs_function_definition *)&k_hs_fn_2bf08,
    (const hs_function_definition *)&k_hs_fn_2bf18, (const hs_function_definition *)&k_hs_fn_2bf28, (const hs_function_definition *)&k_hs_fn_2bf38,
    (const hs_function_definition *)&k_hs_fn_2bf4c, (const hs_function_definition *)&k_hs_fn_2bf5c, (const hs_function_definition *)&k_hs_fn_2bf70,
    (const hs_function_definition *)&k_hs_fn_2bf80, (const hs_function_definition *)&k_hs_fn_2bf94, (const hs_function_definition *)&k_hs_fn_2bfa8,
    (const hs_function_definition *)&k_hs_fn_2bfbc, (const hs_function_definition *)&k_hs_fn_2bfd0, (const hs_function_definition *)&k_hs_fn_2bfe4,
    (const hs_function_definition *)&k_hs_fn_2bff8, (const hs_function_definition *)&k_hs_fn_2c008, (const hs_function_definition *)&k_hs_fn_2c020,
    (const hs_function_definition *)&k_hs_fn_2c038, (const hs_function_definition *)&k_hs_fn_2c050, (const hs_function_definition *)&k_hs_fn_2c068,
    (const hs_function_definition *)&k_hs_fn_2c07c, (const hs_function_definition *)&k_hs_fn_2c090, (const hs_function_definition *)&k_hs_fn_2c0a8,
    (const hs_function_definition *)&k_hs_fn_2c0b8, (const hs_function_definition *)&k_hs_fn_2c0c8, (const hs_function_definition *)&k_hs_fn_2c0d8,
    (const hs_function_definition *)&k_hs_fn_2c0ec, (const hs_function_definition *)&k_hs_fn_2c100, (const hs_function_definition *)&k_hs_fn_2c114,
    (const hs_function_definition *)&k_hs_fn_2c128, (const hs_function_definition *)&k_hs_fn_2c13c, (const hs_function_definition *)&k_hs_fn_2c150,
    (const hs_function_definition *)&k_hs_fn_2c164, (const hs_function_definition *)&k_hs_fn_2c178, (const hs_function_definition *)&k_hs_fn_2c18c,
    (const hs_function_definition *)&k_hs_fn_2c1a0, (const hs_function_definition *)&k_hs_fn_2c1b4, (const hs_function_definition *)&k_hs_fn_2c1c8,
    (const hs_function_definition *)&k_hs_fn_2c1dc, (const hs_function_definition *)&k_hs_fn_2c1f0, (const hs_function_definition *)&k_hs_fn_2c204,
    (const hs_function_definition *)&k_hs_fn_2c21c, (const hs_function_definition *)&k_hs_fn_2c234, (const hs_function_definition *)&k_hs_fn_2c24c,
    (const hs_function_definition *)&k_hs_fn_2c260, (const hs_function_definition *)&k_hs_fn_2c274, (const hs_function_definition *)&k_hs_fn_2c288,
    (const hs_function_definition *)&k_hs_fn_2c298, (const hs_function_definition *)&k_hs_fn_2c2a8, (const hs_function_definition *)&k_hs_fn_2c2bc,
    (const hs_function_definition *)&k_hs_fn_2c2cc, (const hs_function_definition *)&k_hs_fn_2c2e4, (const hs_function_definition *)&k_hs_fn_2c2fc,
    (const hs_function_definition *)&k_hs_fn_2c314, (const hs_function_definition *)&k_hs_fn_2c32c, (const hs_function_definition *)&k_hs_fn_2c344,
    (const hs_function_definition *)&k_hs_fn_2c360, (const hs_function_definition *)&k_hs_fn_2c374, (const hs_function_definition *)&k_hs_fn_2c388,
    (const hs_function_definition *)&k_hs_fn_2c39c, (const hs_function_definition *)&k_hs_fn_2c3b4, (const hs_function_definition *)&k_hs_fn_2c3c8,
    (const hs_function_definition *)&k_hs_fn_2c3dc, (const hs_function_definition *)&k_hs_fn_2c3f0, (const hs_function_definition *)&k_hs_fn_2c404,
    (const hs_function_definition *)&k_hs_fn_2c418, (const hs_function_definition *)&k_hs_fn_2c42c, (const hs_function_definition *)&k_hs_fn_2c440,
    (const hs_function_definition *)&k_hs_fn_2c458, (const hs_function_definition *)&k_hs_fn_2c470, (const hs_function_definition *)&k_hs_fn_2c48c,
    (const hs_function_definition *)&k_hs_fn_2c4a8, (const hs_function_definition *)&k_hs_fn_2c4c0, (const hs_function_definition *)&k_hs_fn_2c4dc,
    (const hs_function_definition *)&k_hs_fn_2c4f8, (const hs_function_definition *)&k_hs_fn_2c50c, (const hs_function_definition *)&k_hs_fn_2c520,
    (const hs_function_definition *)&k_hs_fn_2c534, (const hs_function_definition *)&k_hs_fn_2c548, (const hs_function_definition *)&k_hs_fn_2c558,
    (const hs_function_definition *)&k_hs_fn_2c56c, (const hs_function_definition *)&k_hs_fn_2c580, (const hs_function_definition *)&k_hs_fn_2c594,
    (const hs_function_definition *)&k_hs_fn_2c5a8, (const hs_function_definition *)&k_hs_fn_2c5bc, (const hs_function_definition *)&k_hs_fn_2c5d0,
    (const hs_function_definition *)&k_hs_fn_2c5e8, (const hs_function_definition *)&k_hs_fn_2c5fc, (const hs_function_definition *)&k_hs_fn_2c610,
    (const hs_function_definition *)&k_hs_fn_2c624, (const hs_function_definition *)&k_hs_fn_2c638, (const hs_function_definition *)&k_hs_fn_2c650,
    (const hs_function_definition *)&k_hs_fn_2c668, (const hs_function_definition *)&k_hs_fn_2c67c, (const hs_function_definition *)&k_hs_fn_2c690,
    (const hs_function_definition *)&k_hs_fn_2c6a4, (const hs_function_definition *)&k_hs_fn_2c6bc, (const hs_function_definition *)&k_hs_fn_2c6d4,
    (const hs_function_definition *)&k_hs_fn_2c6e8, (const hs_function_definition *)&k_hs_fn_2c6fc, (const hs_function_definition *)&k_hs_fn_2c710,
    (const hs_function_definition *)&k_hs_fn_2c728, (const hs_function_definition *)&k_hs_fn_2c740, (const hs_function_definition *)&k_hs_fn_2c758,
    (const hs_function_definition *)&k_hs_fn_2c770, (const hs_function_definition *)&k_hs_fn_2c788, (const hs_function_definition *)&k_hs_fn_2c79c,
    (const hs_function_definition *)&k_hs_fn_2c7b0, (const hs_function_definition *)&k_hs_fn_2c7c0, (const hs_function_definition *)&k_hs_fn_2c7d4,
    (const hs_function_definition *)&k_hs_fn_2c7e8, (const hs_function_definition *)&k_hs_fn_2c7fc, (const hs_function_definition *)&k_hs_fn_2c810,
    (const hs_function_definition *)&k_hs_fn_2c824, (const hs_function_definition *)&k_hs_fn_2c838, (const hs_function_definition *)&k_hs_fn_2c84c,
    (const hs_function_definition *)&k_hs_fn_2c860, (const hs_function_definition *)&k_hs_fn_2c874, (const hs_function_definition *)&k_hs_fn_2c888,
    (const hs_function_definition *)&k_hs_fn_2c89c, (const hs_function_definition *)&k_hs_fn_2c8b0, (const hs_function_definition *)&k_hs_fn_2c8c4,
    (const hs_function_definition *)&k_hs_fn_2c8d8, (const hs_function_definition *)&k_hs_fn_2c8ec, (const hs_function_definition *)&k_hs_fn_2c900,
    (const hs_function_definition *)&k_hs_fn_2c914, (const hs_function_definition *)&k_hs_fn_2c928, (const hs_function_definition *)&k_hs_fn_2c940,
    (const hs_function_definition *)&k_hs_fn_2c958, (const hs_function_definition *)&k_hs_fn_2c96c, (const hs_function_definition *)&k_hs_fn_2c980,
    (const hs_function_definition *)&k_hs_fn_2c994, (const hs_function_definition *)&k_hs_fn_2c9a8, (const hs_function_definition *)&k_hs_fn_2c9bc,
    (const hs_function_definition *)&k_hs_fn_2c9d0, (const hs_function_definition *)&k_hs_fn_2c9e4, (const hs_function_definition *)&k_hs_fn_2c9f8,
    (const hs_function_definition *)&k_hs_fn_2ca10, (const hs_function_definition *)&k_hs_fn_2ca24, (const hs_function_definition *)&k_hs_fn_2ca38,
    (const hs_function_definition *)&k_hs_fn_2ca4c, (const hs_function_definition *)&k_hs_fn_2ca60, (const hs_function_definition *)&k_hs_fn_2ca74,
    (const hs_function_definition *)&k_hs_fn_2ca88, (const hs_function_definition *)&k_hs_fn_2caa0, (const hs_function_definition *)&k_hs_fn_2cab4,
    (const hs_function_definition *)&k_hs_fn_2cad0, (const hs_function_definition *)&k_hs_fn_2caec, (const hs_function_definition *)&k_hs_fn_2cafc,
    (const hs_function_definition *)&k_hs_fn_2cb0c, (const hs_function_definition *)&k_hs_fn_2cb1c, (const hs_function_definition *)&k_hs_fn_2cb2c,
    (const hs_function_definition *)&k_hs_fn_2cb40, (const hs_function_definition *)&k_hs_fn_2cb54, (const hs_function_definition *)&k_hs_fn_2cb64,
    (const hs_function_definition *)&k_hs_fn_2cb78, (const hs_function_definition *)&k_hs_fn_2cb8c, (const hs_function_definition *)&k_hs_fn_2cba0,
    (const hs_function_definition *)&k_hs_fn_2cbb0, (const hs_function_definition *)&k_hs_fn_2cbc4, (const hs_function_definition *)&k_hs_fn_2cbd8,
    (const hs_function_definition *)&k_hs_fn_2cbec, (const hs_function_definition *)&k_hs_fn_2cbfc, (const hs_function_definition *)&k_hs_fn_2cc10,
    (const hs_function_definition *)&k_hs_fn_2cc24, (const hs_function_definition *)&k_hs_fn_2cc38, (const hs_function_definition *)&k_hs_fn_2cc4c,
    (const hs_function_definition *)&k_hs_fn_2cc60, (const hs_function_definition *)&k_hs_fn_2cc78, (const hs_function_definition *)&k_hs_fn_2cc8c,
    (const hs_function_definition *)&k_hs_fn_2cca0, (const hs_function_definition *)&k_hs_fn_2ccb4, (const hs_function_definition *)&k_hs_fn_2ccc8,
    (const hs_function_definition *)&k_hs_fn_2ccdc, (const hs_function_definition *)&k_hs_fn_2ccf0, (const hs_function_definition *)&k_hs_fn_2cd04,
    (const hs_function_definition *)&k_hs_fn_2cd18, (const hs_function_definition *)&k_hs_fn_2cd2c, (const hs_function_definition *)&k_hs_fn_2cd40,
    (const hs_function_definition *)&k_hs_fn_2cd54, (const hs_function_definition *)&k_hs_fn_2cd68, (const hs_function_definition *)&k_hs_fn_2cd7c,
    (const hs_function_definition *)&k_hs_fn_2cd90, (const hs_function_definition *)&k_hs_fn_2cda4, (const hs_function_definition *)&k_hs_fn_2cdb8,
    (const hs_function_definition *)&k_hs_fn_2cdc8, (const hs_function_definition *)&k_hs_fn_2cddc, (const hs_function_definition *)&k_hs_fn_2cdf0,
    (const hs_function_definition *)&k_hs_fn_2ce00, (const hs_function_definition *)&k_hs_fn_2ce14, (const hs_function_definition *)&k_hs_fn_2ce28,
    (const hs_function_definition *)&k_hs_fn_2ce3c, (const hs_function_definition *)&k_hs_fn_2ce50, (const hs_function_definition *)&k_hs_fn_2ce64,
    (const hs_function_definition *)&k_hs_fn_2ce78, (const hs_function_definition *)&k_hs_fn_2ce8c, (const hs_function_definition *)&k_hs_fn_2cea0,
    (const hs_function_definition *)&k_hs_fn_2ceb4, (const hs_function_definition *)&k_hs_fn_2cec8, (const hs_function_definition *)&k_hs_fn_2cedc,
    (const hs_function_definition *)&k_hs_fn_2cef0, (const hs_function_definition *)&k_hs_fn_2cf04, (const hs_function_definition *)&k_hs_fn_2cf18,
    (const hs_function_definition *)&k_hs_fn_2cf2c, (const hs_function_definition *)&k_hs_fn_2cf40, (const hs_function_definition *)&k_hs_fn_2cf54,
    (const hs_function_definition *)&k_hs_fn_2cf6c, (const hs_function_definition *)&k_hs_fn_2cf80, (const hs_function_definition *)&k_hs_fn_2cf98,
    (const hs_function_definition *)&k_hs_fn_2cfac, (const hs_function_definition *)&k_hs_fn_2cfc0, (const hs_function_definition *)&k_hs_fn_2cfd4,
    (const hs_function_definition *)&k_hs_fn_2cfec, (const hs_function_definition *)&k_hs_fn_2d000, (const hs_function_definition *)&k_hs_fn_2d014,
    (const hs_function_definition *)&k_hs_fn_2d028, (const hs_function_definition *)&k_hs_fn_2d03c, (const hs_function_definition *)&k_hs_fn_2d050,
    (const hs_function_definition *)&k_hs_fn_2d064, (const hs_function_definition *)&k_hs_fn_2d074, (const hs_function_definition *)&k_hs_fn_2d088,
    (const hs_function_definition *)&k_hs_fn_2d09c, (const hs_function_definition *)&k_hs_fn_2d0b0, (const hs_function_definition *)&k_hs_fn_2d0c4,
    (const hs_function_definition *)&k_hs_fn_2d0d8, (const hs_function_definition *)&k_hs_fn_2d0ec, (const hs_function_definition *)&k_hs_fn_2d100,
    (const hs_function_definition *)&k_hs_fn_2d114, (const hs_function_definition *)&k_hs_fn_2d128, (const hs_function_definition *)&k_hs_fn_2d13c,
    (const hs_function_definition *)&k_hs_fn_2d150, (const hs_function_definition *)&k_hs_fn_2d164, (const hs_function_definition *)&k_hs_fn_2d178,
    (const hs_function_definition *)&k_hs_fn_2d18c, (const hs_function_definition *)&k_hs_fn_2d1a0, (const hs_function_definition *)&k_hs_fn_2d1b4,
    (const hs_function_definition *)&k_hs_fn_2d1cc, (const hs_function_definition *)&k_hs_fn_2d1e4, (const hs_function_definition *)&k_hs_fn_2d1fc,
    (const hs_function_definition *)&k_hs_fn_2d210, (const hs_function_definition *)&k_hs_fn_2d224, (const hs_function_definition *)&k_hs_fn_2d238,
    (const hs_function_definition *)&k_hs_fn_2d24c, (const hs_function_definition *)&k_hs_fn_2d260, (const hs_function_definition *)&k_hs_fn_2d274,
    (const hs_function_definition *)&k_hs_fn_2d284, (const hs_function_definition *)&k_hs_fn_2d294, (const hs_function_definition *)&k_hs_fn_2d2a8,
    (const hs_function_definition *)&k_hs_fn_2d2bc, (const hs_function_definition *)&k_hs_fn_2d2d0, (const hs_function_definition *)&k_hs_fn_2d2e4,
    (const hs_function_definition *)&k_hs_fn_2d2fc, (const hs_function_definition *)&k_hs_fn_2d310, (const hs_function_definition *)&k_hs_fn_2d324,
    (const hs_function_definition *)&k_hs_fn_2d338, (const hs_function_definition *)&k_hs_fn_2d34c, (const hs_function_definition *)&k_hs_fn_2d360,
    (const hs_function_definition *)&k_hs_fn_2d374, (const hs_function_definition *)&k_hs_fn_2d384, (const hs_function_definition *)&k_hs_fn_2d39c,
    (const hs_function_definition *)&k_hs_fn_2d3b0, (const hs_function_definition *)&k_hs_fn_2d3c8, (const hs_function_definition *)&k_hs_fn_2d3dc,
    (const hs_function_definition *)&k_hs_fn_2d3f0, (const hs_function_definition *)&k_hs_fn_2d404, (const hs_function_definition *)&k_hs_fn_2d418,
    (const hs_function_definition *)&k_hs_fn_2d42c, (const hs_function_definition *)&k_hs_fn_2d440, (const hs_function_definition *)&k_hs_fn_2d454,
    (const hs_function_definition *)&k_hs_fn_2d468, (const hs_function_definition *)&k_hs_fn_2d47c, (const hs_function_definition *)&k_hs_fn_2d490,
    (const hs_function_definition *)&k_hs_fn_2d4a4, (const hs_function_definition *)&k_hs_fn_2d4b8, (const hs_function_definition *)&k_hs_fn_2d4cc,
    (const hs_function_definition *)&k_hs_fn_2d4e0, (const hs_function_definition *)&k_hs_fn_2d4f0, (const hs_function_definition *)&k_hs_fn_2d504,
    (const hs_function_definition *)&k_hs_fn_2d518, (const hs_function_definition *)&k_hs_fn_2d52c, (const hs_function_definition *)&k_hs_fn_2d540,
    (const hs_function_definition *)&k_hs_fn_2d558, (const hs_function_definition *)&k_hs_fn_2d570, (const hs_function_definition *)&k_hs_fn_2d588,
    (const hs_function_definition *)&k_hs_fn_2d59c, (const hs_function_definition *)&k_hs_fn_2d5b0, (const hs_function_definition *)&k_hs_fn_2d5c4,
    (const hs_function_definition *)&k_hs_fn_2d5d8, (const hs_function_definition *)&k_hs_fn_2d5e8, (const hs_function_definition *)&k_hs_fn_2d5f8,
    (const hs_function_definition *)&k_hs_fn_2d608, (const hs_function_definition *)&k_hs_fn_2d618, (const hs_function_definition *)&k_hs_fn_2d628,
    (const hs_function_definition *)&k_hs_fn_2d63c, (const hs_function_definition *)&k_hs_fn_2d650, (const hs_function_definition *)&k_hs_fn_2d664,
    (const hs_function_definition *)&k_hs_fn_2d678, (const hs_function_definition *)&k_hs_fn_2d690, (const hs_function_definition *)&k_hs_fn_2d6a8,
    (const hs_function_definition *)&k_hs_fn_2d6c4, (const hs_function_definition *)&k_hs_fn_2d6e0, (const hs_function_definition *)&k_hs_fn_2d700,
    (const hs_function_definition *)&k_hs_fn_2d720, (const hs_function_definition *)&k_hs_fn_2d744, (const hs_function_definition *)&k_hs_fn_2d768,
    (const hs_function_definition *)&k_hs_fn_2d77c, (const hs_function_definition *)&k_hs_fn_2d790, (const hs_function_definition *)&k_hs_fn_2d7a4,
    (const hs_function_definition *)&k_hs_fn_2d7b8, (const hs_function_definition *)&k_hs_fn_2d7cc, (const hs_function_definition *)&k_hs_fn_2d7e0,
    (const hs_function_definition *)&k_hs_fn_2d7f4, (const hs_function_definition *)&k_hs_fn_2d808, (const hs_function_definition *)&k_hs_fn_2d81c,
    (const hs_function_definition *)&k_hs_fn_2d830, (const hs_function_definition *)&k_hs_fn_2d844, (const hs_function_definition *)&k_hs_fn_2d858,
    (const hs_function_definition *)&k_hs_fn_2d86c, (const hs_function_definition *)&k_hs_fn_2d880, (const hs_function_definition *)&k_hs_fn_2d894,
    (const hs_function_definition *)&k_hs_fn_2d8a8, (const hs_function_definition *)&k_hs_fn_2d8bc, (const hs_function_definition *)&k_hs_fn_2d8d0,
    (const hs_function_definition *)&k_hs_fn_2d8e4, (const hs_function_definition *)&k_hs_fn_2d8f4, (const hs_function_definition *)&k_hs_fn_2d908,
    (const hs_function_definition *)&k_hs_fn_2d91c, (const hs_function_definition *)&k_hs_fn_2d930, (const hs_function_definition *)&k_hs_fn_2d940,
    (const hs_function_definition *)&k_hs_fn_2d954, (const hs_function_definition *)&k_hs_fn_2d968, (const hs_function_definition *)&k_hs_fn_2d97c,
    (const hs_function_definition *)&k_hs_fn_2d990, (const hs_function_definition *)&k_hs_fn_2d9a4, (const hs_function_definition *)&k_hs_fn_2d9b8,
    (const hs_function_definition *)&k_hs_fn_2d9d0, (const hs_function_definition *)&k_hs_fn_2d9e4, (const hs_function_definition *)&k_hs_fn_2d9fc,
    (const hs_function_definition *)&k_hs_fn_2da10, (const hs_function_definition *)&k_hs_fn_2da28, (const hs_function_definition *)&k_hs_fn_2da40,
    (const hs_function_definition *)&k_hs_fn_2da5c, (const hs_function_definition *)&k_hs_fn_2da70, (const hs_function_definition *)&k_hs_fn_2da88,
    (const hs_function_definition *)&k_hs_fn_2da9c, (const hs_function_definition *)&k_hs_fn_2dab4, (const hs_function_definition *)&k_hs_fn_2dac8,
    (const hs_function_definition *)&k_hs_fn_2dae0, (const hs_function_definition *)&k_hs_fn_2daf4, (const hs_function_definition *)&k_hs_fn_2db0c,
    (const hs_function_definition *)&k_hs_fn_2db20, (const hs_function_definition *)&k_hs_fn_2db38, (const hs_function_definition *)&k_hs_fn_2db50,
    (const hs_function_definition *)&k_hs_fn_2db6c, (const hs_function_definition *)&k_hs_fn_2db80, (const hs_function_definition *)&k_hs_fn_2db98,
    (const hs_function_definition *)&k_hs_fn_2dbac, (const hs_function_definition *)&k_hs_fn_2dbc4, (const hs_function_definition *)&k_hs_fn_2dbd8,
    (const hs_function_definition *)&k_hs_fn_2dbf0, (const hs_function_definition *)&k_hs_fn_2dc08, (const hs_function_definition *)&k_hs_fn_2dc24,
    (const hs_function_definition *)&k_hs_fn_2dc38, (const hs_function_definition *)&k_hs_fn_2dc50, (const hs_function_definition *)&k_hs_fn_2dc64,
    (const hs_function_definition *)&k_hs_fn_2dc7c, (const hs_function_definition *)&k_hs_fn_2dc90, (const hs_function_definition *)&k_hs_fn_2dca8,
    (const hs_function_definition *)&k_hs_fn_2dcbc, (const hs_function_definition *)&k_hs_fn_2dcd4, (const hs_function_definition *)&k_hs_fn_2dce8,
    (const hs_function_definition *)&k_hs_fn_2dd00, (const hs_function_definition *)&k_hs_fn_2dd14, (const hs_function_definition *)&k_hs_fn_2dd2c,
    (const hs_function_definition *)&k_hs_fn_2dd40, (const hs_function_definition *)&k_hs_fn_2dd58, (const hs_function_definition *)&k_hs_fn_2dd6c,
    (const hs_function_definition *)&k_hs_fn_2dd84, (const hs_function_definition *)&k_hs_fn_2dd98, (const hs_function_definition *)&k_hs_fn_2ddb0,
    (const hs_function_definition *)&k_hs_fn_2ddc4, (const hs_function_definition *)&k_hs_fn_2dddc, (const hs_function_definition *)&k_hs_fn_2ddf0,
    (const hs_function_definition *)&k_hs_fn_2de08, (const hs_function_definition *)&k_hs_fn_2de1c, (const hs_function_definition *)&k_hs_fn_2de34,
    (const hs_function_definition *)&k_hs_fn_2de4c, (const hs_function_definition *)&k_hs_fn_2de68, (const hs_function_definition *)&k_hs_fn_2de7c,
    (const hs_function_definition *)&k_hs_fn_2de94, (const hs_function_definition *)&k_hs_fn_2dea8, (const hs_function_definition *)&k_hs_fn_2dec0,
    (const hs_function_definition *)&k_hs_fn_2ded4, (const hs_function_definition *)&k_hs_fn_2deec, (const hs_function_definition *)&k_hs_fn_2df04,
    (const hs_function_definition *)&k_hs_fn_2df20, (const hs_function_definition *)&k_hs_fn_2df38, (const hs_function_definition *)&k_hs_fn_2df54,
    (const hs_function_definition *)&k_hs_fn_2df6c, (const hs_function_definition *)&k_hs_fn_2df88, (const hs_function_definition *)&k_hs_fn_2dfa0,
    (const hs_function_definition *)&k_hs_fn_2dfbc, (const hs_function_definition *)&k_hs_fn_2dfd4, (const hs_function_definition *)&k_hs_fn_2dfec,
    (const hs_function_definition *)&k_hs_fn_2e004, (const hs_function_definition *)&k_hs_fn_2e020, (const hs_function_definition *)&k_hs_fn_2e034,
    (const hs_function_definition *)&k_hs_fn_2e04c, (const hs_function_definition *)&k_hs_fn_2e060, (const hs_function_definition *)&k_hs_fn_2e078,
    (const hs_function_definition *)&k_hs_fn_2e08c, (const hs_function_definition *)&k_hs_fn_2e0a4, (const hs_function_definition *)&k_hs_fn_2e0bc,
    (const hs_function_definition *)&k_hs_fn_2e0d8, (const hs_function_definition *)&k_hs_fn_2e0f0, (const hs_function_definition *)&k_hs_fn_2e10c,
    (const hs_function_definition *)&k_hs_fn_2e120, (const hs_function_definition *)&k_hs_fn_2e138, (const hs_function_definition *)&k_hs_fn_2e14c,
    (const hs_function_definition *)&k_hs_fn_2e164, (const hs_function_definition *)&k_hs_fn_2e178, (const hs_function_definition *)&k_hs_fn_2e18c,
    (const hs_function_definition *)&k_hs_fn_2e1a0, (const hs_function_definition *)&k_hs_fn_2e1b4, (const hs_function_definition *)&k_hs_fn_2e1c8,
    (const hs_function_definition *)&k_hs_fn_2e1dc, (const hs_function_definition *)&k_hs_fn_2e1f0, (const hs_function_definition *)&k_hs_fn_2e204,
    (const hs_function_definition *)&k_hs_fn_2e218, (const hs_function_definition *)&k_hs_fn_2e22c, (const hs_function_definition *)&k_hs_fn_2e240,
    (const hs_function_definition *)&k_hs_fn_2e254, (const hs_function_definition *)&k_hs_fn_2e268, (const hs_function_definition *)&k_hs_fn_2e27c,
    (const hs_function_definition *)&k_hs_fn_2e290, (const hs_function_definition *)&k_hs_fn_2e2a4, (const hs_function_definition *)&k_hs_fn_2e2b8,
    (const hs_function_definition *)&k_hs_fn_2e2d0, (const hs_function_definition *)&k_hs_fn_2e2e4, (const hs_function_definition *)&k_hs_fn_2e2f8,
    (const hs_function_definition *)&k_hs_fn_2e30c, (const hs_function_definition *)&k_hs_fn_2e324, (const hs_function_definition *)&k_hs_fn_2e338,
    (const hs_function_definition *)&k_hs_fn_2e350, (const hs_function_definition *)&k_hs_fn_2e364, (const hs_function_definition *)&k_hs_fn_2e378,
    (const hs_function_definition *)&k_hs_fn_2e38c, (const hs_function_definition *)&k_hs_fn_2e3a4, (const hs_function_definition *)&k_hs_fn_2e3b8,
    (const hs_function_definition *)&k_hs_fn_2e3d0, (const hs_function_definition *)&k_hs_fn_2e3e4, (const hs_function_definition *)&k_hs_fn_2e3f8,
    (const hs_function_definition *)&k_hs_fn_2e40c, (const hs_function_definition *)&k_hs_fn_2e424, (const hs_function_definition *)&k_hs_fn_2e438,
    (const hs_function_definition *)&k_hs_fn_2e44c, (const hs_function_definition *)&k_hs_fn_2e460, (const hs_function_definition *)&k_hs_fn_2e478,
    (const hs_function_definition *)&k_hs_fn_2e48c, (const hs_function_definition *)&k_hs_fn_2e4a4, (const hs_function_definition *)&k_hs_fn_2e4b8,
    (const hs_function_definition *)&k_hs_fn_2e4cc, (const hs_function_definition *)&k_hs_fn_2e4e0, (const hs_function_definition *)&k_hs_fn_2e4f4,
    (const hs_function_definition *)&k_hs_fn_2e508, (const hs_function_definition *)&k_hs_fn_2e51c, (const hs_function_definition *)&k_hs_fn_2e530,
    (const hs_function_definition *)&k_hs_fn_2e544, (const hs_function_definition *)&k_hs_fn_2e558, (const hs_function_definition *)&k_hs_fn_2e56c,
    (const hs_function_definition *)&k_hs_fn_2e580, (const hs_function_definition *)&k_hs_fn_2e598, (const hs_function_definition *)&k_hs_fn_2e5ac,
    (const hs_function_definition *)&k_hs_fn_2e5c0, (const hs_function_definition *)&k_hs_fn_2e5d4, (const hs_function_definition *)&k_hs_fn_2e5e8,
    (const hs_function_definition *)&k_hs_fn_2e5fc, (const hs_function_definition *)&k_hs_fn_2e610, (const hs_function_definition *)&k_hs_fn_2e620,
    (const hs_function_definition *)&k_hs_fn_2e634, (const hs_function_definition *)&k_hs_fn_2e648, (const hs_function_definition *)&k_hs_fn_2e65c,
    (const hs_function_definition *)&k_hs_fn_2e670, (const hs_function_definition *)&k_hs_fn_2e684, (const hs_function_definition *)&k_hs_fn_2e698,
    (const hs_function_definition *)&k_hs_fn_2e6b0, (const hs_function_definition *)&k_hs_fn_2e6c4, (const hs_function_definition *)&k_hs_fn_2e6d8,
    (const hs_function_definition *)&k_hs_fn_2e6ec, (const hs_function_definition *)&k_hs_fn_2e704, (const hs_function_definition *)&k_hs_fn_2e714,
    (const hs_function_definition *)&k_hs_fn_2e728, (const hs_function_definition *)&k_hs_fn_2e738, (const hs_function_definition *)&k_hs_fn_2e74c,
    (const hs_function_definition *)&k_hs_fn_2e75c, (const hs_function_definition *)&k_hs_fn_2e770, (const hs_function_definition *)&k_hs_fn_2e784,
    (const hs_function_definition *)&k_hs_fn_2e79c, (const hs_function_definition *)&k_hs_fn_2e7ac, (const hs_function_definition *)&k_hs_fn_2e7c0,
    (const hs_function_definition *)&k_hs_fn_2e7d4, (const hs_function_definition *)&k_hs_fn_2e7e8, (const hs_function_definition *)&k_hs_fn_2e7fc,
    (const hs_function_definition *)&k_hs_fn_2e814, (const hs_function_definition *)&k_hs_fn_2e828, (const hs_function_definition *)&k_hs_fn_2e840,
    (const hs_function_definition *)&k_hs_fn_2e854, (const hs_function_definition *)&k_hs_fn_2e86c, (const hs_function_definition *)&k_hs_fn_2e880,
    (const hs_function_definition *)&k_hs_fn_2e894, (const hs_function_definition *)&k_hs_fn_2e8ac, (const hs_function_definition *)&k_hs_fn_2e8c0,
    (const hs_function_definition *)&k_hs_fn_2e8d8, (const hs_function_definition *)&k_hs_fn_2e8f0, (const hs_function_definition *)&k_hs_fn_2e90c,
    (const hs_function_definition *)&k_hs_fn_2e928, (const hs_function_definition *)&k_hs_fn_2e948, (const hs_function_definition *)&k_hs_fn_2e964,
    (const hs_function_definition *)&k_hs_fn_2e978, (const hs_function_definition *)&k_hs_fn_2e98c, (const hs_function_definition *)&k_hs_fn_2e99c,
    (const hs_function_definition *)&k_hs_fn_2e9b4, (const hs_function_definition *)&k_hs_fn_2e9c8, (const hs_function_definition *)&k_hs_fn_2e9d8,
    (const hs_function_definition *)&k_hs_fn_2e9e8, (const hs_function_definition *)&k_hs_fn_2e9fc, (const hs_function_definition *)&k_hs_fn_2ea18,
    (const hs_function_definition *)&k_hs_fn_2ea2c, (const hs_function_definition *)&k_hs_fn_2ea40, (const hs_function_definition *)&k_hs_fn_2ea54,
    (const hs_function_definition *)&k_hs_fn_2ea74, (const hs_function_definition *)&k_hs_fn_2ea84, (const hs_function_definition *)&k_hs_fn_2ea94,
    (const hs_function_definition *)&k_hs_fn_2eaa8, (const hs_function_definition *)&k_hs_fn_2eabc, (const hs_function_definition *)&k_hs_fn_2ead0,
    (const hs_function_definition *)&k_hs_fn_2eae0, (const hs_function_definition *)&k_hs_fn_2eaf0, (const hs_function_definition *)&k_hs_fn_2eb00,
    (const hs_function_definition *)&k_hs_fn_2eb14, (const hs_function_definition *)&k_hs_fn_2eb28, (const hs_function_definition *)&k_hs_fn_2eb3c,
    (const hs_function_definition *)&k_hs_fn_2eb4c, (const hs_function_definition *)&k_hs_fn_2eb5c, (const hs_function_definition *)&k_hs_fn_2eb6c,
    (const hs_function_definition *)&k_hs_fn_2eb80, (const hs_function_definition *)&k_hs_fn_2eb94, (const hs_function_definition *)&k_hs_fn_2eba8,
    (const hs_function_definition *)&k_hs_fn_2ebb8, (const hs_function_definition *)&k_hs_fn_2ebc8, (const hs_function_definition *)&k_hs_fn_2ebdc,
    (const hs_function_definition *)&k_hs_fn_2ebec, (const hs_function_definition *)&k_hs_fn_2ebfc, (const hs_function_definition *)&k_hs_fn_2ec0c,
    (const hs_function_definition *)&k_hs_fn_2ec1c, (const hs_function_definition *)&k_hs_fn_2ec2c, (const hs_function_definition *)&k_hs_fn_2ec3c,
    (const hs_function_definition *)&k_hs_fn_2ec4c, (const hs_function_definition *)&k_hs_fn_2ec5c, (const hs_function_definition *)&k_hs_fn_2ec6c,
    (const hs_function_definition *)&k_hs_fn_2ec7c, (const hs_function_definition *)&k_hs_fn_2ec8c, (const hs_function_definition *)&k_hs_fn_2ec9c,
    (const hs_function_definition *)&k_hs_fn_2ecac, (const hs_function_definition *)&k_hs_fn_2ecbc, (const hs_function_definition *)&k_hs_fn_2eccc,
    (const hs_function_definition *)&k_hs_fn_2ecdc, (const hs_function_definition *)&k_hs_fn_2ecec, (const hs_function_definition *)&k_hs_fn_2ecfc,
    (const hs_function_definition *)&k_hs_fn_2ed0c, (const hs_function_definition *)&k_hs_fn_2ed1c, (const hs_function_definition *)&k_hs_fn_2ed2c,
    (const hs_function_definition *)&k_hs_fn_2ed3c, (const hs_function_definition *)&k_hs_fn_2ed4c, (const hs_function_definition *)&k_hs_fn_2ed60,
    (const hs_function_definition *)&k_hs_fn_2ed74, (const hs_function_definition *)&k_hs_fn_2ed88, (const hs_function_definition *)&k_hs_fn_2ed9c,
    (const hs_function_definition *)&k_hs_fn_2edb0, (const hs_function_definition *)&k_hs_fn_2edc4, (const hs_function_definition *)&k_hs_fn_2edd4,
    (const hs_function_definition *)&k_hs_fn_2ede4, (const hs_function_definition *)&k_hs_fn_2edf4, (const hs_function_definition *)&k_hs_fn_2ee08,
    (const hs_function_definition *)&k_hs_fn_2ee18, (const hs_function_definition *)&k_hs_fn_2ee28, (const hs_function_definition *)&k_hs_fn_2ee3c,
    (const hs_function_definition *)&k_hs_fn_2ee50, (const hs_function_definition *)&k_hs_fn_2ee60, (const hs_function_definition *)&k_hs_fn_2ee70,
    (const hs_function_definition *)&k_hs_fn_2ee84, (const hs_function_definition *)&k_hs_fn_2ee98, (const hs_function_definition *)&k_hs_fn_2eea8,
    (const hs_function_definition *)&k_hs_fn_2eeb8, (const hs_function_definition *)&k_hs_fn_2eed0, (const hs_function_definition *)&k_hs_fn_2eeec,
    (const hs_function_definition *)&k_hs_fn_2ef00, (const hs_function_definition *)&k_hs_fn_2ef10, (const hs_function_definition *)&k_hs_fn_2ef24,
    (const hs_function_definition *)&k_hs_fn_2ef38, (const hs_function_definition *)&k_hs_fn_2ef50, (const hs_function_definition *)&k_hs_fn_2ef64,
    (const hs_function_definition *)&k_hs_fn_2ef78, (const hs_function_definition *)&k_hs_fn_2ef8c, (const hs_function_definition *)&k_hs_fn_2ef9c,
    (const hs_function_definition *)&k_hs_fn_2efac, (const hs_function_definition *)&k_hs_fn_2efbc, (const hs_function_definition *)&k_hs_fn_2efd0,
    (const hs_function_definition *)&k_hs_fn_2efe4, (const hs_function_definition *)&k_hs_fn_2eff8, (const hs_function_definition *)&k_hs_fn_2f00c,
    (const hs_function_definition *)&k_hs_fn_2f020, (const hs_function_definition *)&k_hs_fn_2f034, (const hs_function_definition *)&k_hs_fn_2f048,
    (const hs_function_definition *)&k_hs_fn_2f05c, (const hs_function_definition *)&k_hs_fn_2f070, (const hs_function_definition *)&k_hs_fn_2f084,
    (const hs_function_definition *)&k_hs_fn_2f094, (const hs_function_definition *)&k_hs_fn_2f0a8, (const hs_function_definition *)&k_hs_fn_2f0c0,
    (const hs_function_definition *)&k_hs_fn_2f0d0, (const hs_function_definition *)&k_hs_fn_2f0e0, (const hs_function_definition *)&k_hs_fn_2f0f0,
    (const hs_function_definition *)&k_hs_fn_2f100, (const hs_function_definition *)&k_hs_fn_2f110, (const hs_function_definition *)&k_hs_fn_2f124,
    (const hs_function_definition *)&k_hs_fn_2f134, (const hs_function_definition *)&k_hs_fn_2f144, (const hs_function_definition *)&k_hs_fn_2f154,
    (const hs_function_definition *)&k_hs_fn_2f168, (const hs_function_definition *)&k_hs_fn_2f178, (const hs_function_definition *)&k_hs_fn_2f188,
    (const hs_function_definition *)&k_hs_fn_2f19c, (const hs_function_definition *)&k_hs_fn_2f1b0, (const hs_function_definition *)&k_hs_fn_2f1c4,
    (const hs_function_definition *)&k_hs_fn_2f1d8, (const hs_function_definition *)&k_hs_fn_2f1ec, (const hs_function_definition *)&k_hs_fn_2f200,
    (const hs_function_definition *)&k_hs_fn_2f214, (const hs_function_definition *)&k_hs_fn_2f228, (const hs_function_definition *)&k_hs_fn_2f23c,
    (const hs_function_definition *)&k_hs_fn_2f250, (const hs_function_definition *)&k_hs_fn_2f264, (const hs_function_definition *)&k_hs_fn_2f274,
    (const hs_function_definition *)&k_hs_fn_2f288, (const hs_function_definition *)&k_hs_fn_2f2a0, (const hs_function_definition *)&k_hs_fn_2f2b8,
    (const hs_function_definition *)&k_hs_fn_2f2c8, (const hs_function_definition *)&k_hs_fn_2f2d8, (const hs_function_definition *)&k_hs_fn_2f2e8,
    (const hs_function_definition *)&k_hs_fn_2f2f8, (const hs_function_definition *)&k_hs_fn_2f30c, (const hs_function_definition *)&k_hs_fn_2f320,
    (const hs_function_definition *)&k_hs_fn_2f334, (const hs_function_definition *)&k_hs_fn_2f348, (const hs_function_definition *)&k_hs_fn_2f35c,
    (const hs_function_definition *)&k_hs_fn_2f370, (const hs_function_definition *)&k_hs_fn_2f384, (const hs_function_definition *)&k_hs_fn_2f398,
    (const hs_function_definition *)&k_hs_fn_2f3a8, (const hs_function_definition *)&k_hs_fn_2f3bc, (const hs_function_definition *)&k_hs_fn_2f3cc,
    (const hs_function_definition *)&k_hs_fn_2f3e0, (const hs_function_definition *)&k_hs_fn_2f3f4, (const hs_function_definition *)&k_hs_fn_2f408,
    (const hs_function_definition *)&k_hs_fn_2f41c, (const hs_function_definition *)&k_hs_fn_2f42c, (const hs_function_definition *)&k_hs_fn_2f440,
    (const hs_function_definition *)&k_hs_fn_2f450, (const hs_function_definition *)&k_hs_fn_2f464, (const hs_function_definition *)&k_hs_fn_2f474,
    (const hs_function_definition *)&k_hs_fn_2f48c, (const hs_function_definition *)&k_hs_fn_2f4a0, (const hs_function_definition *)&k_hs_fn_2f4b0,
    (const hs_function_definition *)&k_hs_fn_2f4c4, (const hs_function_definition *)&k_hs_fn_2f4d8, (const hs_function_definition *)&k_hs_fn_2f4ec,
    (const hs_function_definition *)&k_hs_fn_2f500, (const hs_function_definition *)&k_hs_fn_2f510, (const hs_function_definition *)&k_hs_fn_2f524,
    (const hs_function_definition *)&k_hs_fn_2f538, (const hs_function_definition *)&k_hs_fn_2f54c, (const hs_function_definition *)&k_hs_fn_2f564,
    (const hs_function_definition *)&k_hs_fn_2f57c, (const hs_function_definition *)&k_hs_fn_2f594, (const hs_function_definition *)&k_hs_fn_2f5ac,
    (const hs_function_definition *)&k_hs_fn_2f5c4, (const hs_function_definition *)&k_hs_fn_2f5dc, (const hs_function_definition *)&k_hs_fn_2f5f4,
    (const hs_function_definition *)&k_hs_fn_2f60c, (const hs_function_definition *)&k_hs_fn_2f624, (const hs_function_definition *)&k_hs_fn_2f640,
    (const hs_function_definition *)&k_hs_fn_2f658, (const hs_function_definition *)&k_hs_fn_2f674, (const hs_function_definition *)&k_hs_fn_2f68c,
    (const hs_function_definition *)&k_hs_fn_2f6a8, (const hs_function_definition *)&k_hs_fn_2f6c0, (const hs_function_definition *)&k_hs_fn_2f6e0,
    (const hs_function_definition *)&k_hs_fn_2f6fc, (const hs_function_definition *)&k_hs_fn_2f718, (const hs_function_definition *)&k_hs_fn_2f734,
    (const hs_function_definition *)&k_hs_fn_2f74c, (const hs_function_definition *)&k_hs_fn_2f75c, (const hs_function_definition *)&k_hs_fn_2f770,
    (const hs_function_definition *)&k_hs_fn_2f780, (const hs_function_definition *)&k_hs_fn_2f794, (const hs_function_definition *)&k_hs_fn_2f7a4,
    (const hs_function_definition *)&k_hs_fn_2f7b4, (const hs_function_definition *)&k_hs_fn_2f7c4, (const hs_function_definition *)&k_hs_fn_2f7d8,
    (const hs_function_definition *)&k_hs_fn_2f7e8, (const hs_function_definition *)&k_hs_fn_2f7f8, (const hs_function_definition *)&k_hs_fn_2f80c,
    (const hs_function_definition *)&k_hs_fn_2f820, (const hs_function_definition *)&k_hs_fn_2f834, (const hs_function_definition *)&k_hs_fn_2f848,
    (const hs_function_definition *)&k_hs_fn_2f85c, (const hs_function_definition *)&k_hs_fn_2f86c, (const hs_function_definition *)&k_hs_fn_2f884,
    (const hs_function_definition *)&k_hs_fn_2f898, (const hs_function_definition *)&k_hs_fn_2f8ac, (const hs_function_definition *)&k_hs_fn_2f8c0,
    (const hs_function_definition *)&k_hs_fn_2f8d4, (const hs_function_definition *)&k_hs_fn_2f8e8, (const hs_function_definition *)&k_hs_fn_2f8fc,
    (const hs_function_definition *)&k_hs_fn_2f910, (const hs_function_definition *)&k_hs_fn_2f924, (const hs_function_definition *)&k_hs_fn_2f938,
    (const hs_function_definition *)&k_hs_fn_2f94c, (const hs_function_definition *)&k_hs_fn_2f960, (const hs_function_definition *)&k_hs_fn_2f974,
    (const hs_function_definition *)&k_hs_fn_2f988, (const hs_function_definition *)&k_hs_fn_2f99c, (const hs_function_definition *)&k_hs_fn_2f9b0,
    (const hs_function_definition *)&k_hs_fn_2f9c4, (const hs_function_definition *)&k_hs_fn_2f9d8, (const hs_function_definition *)&k_hs_fn_2f9ec,
    (const hs_function_definition *)&k_hs_fn_2fa00, (const hs_function_definition *)&k_hs_fn_2fa14, (const hs_function_definition *)&k_hs_fn_2fa28,
    (const hs_function_definition *)&k_hs_fn_2fa3c, (const hs_function_definition *)&k_hs_fn_2fa50, (const hs_function_definition *)&k_hs_fn_2fa64,
    (const hs_function_definition *)&k_hs_fn_2fa78, (const hs_function_definition *)&k_hs_fn_2fa8c, (const hs_function_definition *)&k_hs_fn_2faa0,
    (const hs_function_definition *)&k_hs_fn_2fab4, (const hs_function_definition *)&k_hs_fn_2fac8, (const hs_function_definition *)&k_hs_fn_2fadc,
    (const hs_function_definition *)&k_hs_fn_2faf0, (const hs_function_definition *)&k_hs_fn_2fb04, (const hs_function_definition *)&k_hs_fn_2fb14,
    (const hs_function_definition *)&k_hs_fn_2fb28, (const hs_function_definition *)&k_hs_fn_2fb38, (const hs_function_definition *)&k_hs_fn_2fb4c,
    (const hs_function_definition *)&k_hs_fn_2fb5c, (const hs_function_definition *)&k_hs_fn_2fb70, (const hs_function_definition *)&k_hs_fn_2fb84,
    (const hs_function_definition *)&k_hs_fn_2fb98, (const hs_function_definition *)&k_hs_fn_2fbac, (const hs_function_definition *)&k_hs_fn_2fbc0,
    (const hs_function_definition *)&k_hs_fn_2fbd0, (const hs_function_definition *)&k_hs_fn_2fbe0, (const hs_function_definition *)&k_hs_fn_2fbf0,
    (const hs_function_definition *)&k_hs_fn_2fc00, (const hs_function_definition *)&k_hs_fn_2fc10, (const hs_function_definition *)&k_hs_fn_2fc20,
    (const hs_function_definition *)&k_hs_fn_2fc30, (const hs_function_definition *)&k_hs_fn_2fc40, (const hs_function_definition *)&k_hs_fn_2fc50,
    (const hs_function_definition *)&k_hs_fn_2fc70, (const hs_function_definition *)&k_hs_fn_2fc84, (const hs_function_definition *)&k_hs_fn_2fc9c,
    (const hs_function_definition *)&k_hs_fn_2fcb4, (const hs_function_definition *)&k_hs_fn_2fcd0, (const hs_function_definition *)&k_hs_fn_2fce8,
    (const hs_function_definition *)&k_hs_fn_2fd04, (const hs_function_definition *)&k_hs_fn_2fd18, (const hs_function_definition *)&k_hs_fn_2fd2c,
    (const hs_function_definition *)&k_hs_fn_2fd40, (const hs_function_definition *)&k_hs_fn_2fd54, (const hs_function_definition *)&k_hs_fn_2fd6c,
    (const hs_function_definition *)&k_hs_fn_2fd80, (const hs_function_definition *)&k_hs_fn_2fd98, (const hs_function_definition *)&k_hs_fn_2fdac,
    (const hs_function_definition *)&k_hs_fn_2fdc4, (const hs_function_definition *)&k_hs_fn_2fdd8, (const hs_function_definition *)&k_hs_fn_2fdec,
    (const hs_function_definition *)&k_hs_fn_2fe00, (const hs_function_definition *)&k_hs_fn_2fe14, (const hs_function_definition *)&k_hs_fn_2fe24,
    (const hs_function_definition *)&k_hs_fn_2fe38, (const hs_function_definition *)&k_hs_fn_2fe4c, (const hs_function_definition *)&k_hs_fn_2fe60,
    (const hs_function_definition *)&k_hs_fn_2fe78, (const hs_function_definition *)&k_hs_fn_2fe90, (const hs_function_definition *)&k_hs_fn_2fea4,
    (const hs_function_definition *)&k_hs_fn_2feb8, (const hs_function_definition *)&k_hs_fn_2fecc, (const hs_function_definition *)&k_hs_fn_2fee0,
    (const hs_function_definition *)&k_hs_fn_2fefc, (const hs_function_definition *)&k_hs_fn_2ff10, (const hs_function_definition *)&k_hs_fn_2ff24,
    (const hs_function_definition *)&k_hs_fn_2ff38, (const hs_function_definition *)&k_hs_fn_2ff4c, (const hs_function_definition *)&k_hs_fn_2ff60,
    (const hs_function_definition *)&k_hs_fn_2ff74, (const hs_function_definition *)&k_hs_fn_2ff88, (const hs_function_definition *)&k_hs_fn_2ff98,
    (const hs_function_definition *)&k_hs_fn_2ffa8, (const hs_function_definition *)&k_hs_fn_2ffb8, (const hs_function_definition *)&k_hs_fn_2ffc8,
    (const hs_function_definition *)&k_hs_fn_2ffd8, (const hs_function_definition *)&k_hs_fn_2fff0, (const hs_function_definition *)&k_hs_fn_30004,
    (const hs_function_definition *)&k_hs_fn_3001c, (const hs_function_definition *)&k_hs_fn_30030, (const hs_function_definition *)&k_hs_fn_30044,
    (const hs_function_definition *)&k_hs_fn_30058, (const hs_function_definition *)&k_hs_fn_3006c, (const hs_function_definition *)&k_hs_fn_30080,
    (const hs_function_definition *)&k_hs_fn_30094, (const hs_function_definition *)&k_hs_fn_300a8, (const hs_function_definition *)&k_hs_fn_300bc,
    (const hs_function_definition *)&k_hs_fn_300d0, (const hs_function_definition *)&k_hs_fn_300e4, (const hs_function_definition *)&k_hs_fn_300f8,
    (const hs_function_definition *)&k_hs_fn_3010c, (const hs_function_definition *)&k_hs_fn_30120, (const hs_function_definition *)&k_hs_fn_30130,
    (const hs_function_definition *)&k_hs_fn_30144, (const hs_function_definition *)&k_hs_fn_30158, (const hs_function_definition *)&k_hs_fn_3016c,
    (const hs_function_definition *)&k_hs_fn_3017c, (const hs_function_definition *)&k_hs_fn_3018c, (const hs_function_definition *)&k_hs_fn_3019c,
    (const hs_function_definition *)&k_hs_fn_301b4, (const hs_function_definition *)&k_hs_fn_301cc, (const hs_function_definition *)&k_hs_fn_301e0,
    (const hs_function_definition *)&k_hs_fn_301f4, (const hs_function_definition *)&k_hs_fn_30208, (const hs_function_definition *)&k_hs_fn_3021c,
    (const hs_function_definition *)&k_hs_fn_30230, (const hs_function_definition *)&k_hs_fn_30240, (const hs_function_definition *)&k_hs_fn_30254,
    (const hs_function_definition *)&k_hs_fn_30268, (const hs_function_definition *)&k_hs_fn_3027c, (const hs_function_definition *)&k_hs_fn_30290,
    (const hs_function_definition *)&k_hs_fn_302a0, (const hs_function_definition *)&k_hs_fn_302b4, (const hs_function_definition *)&k_hs_fn_302c8,
    (const hs_function_definition *)&k_hs_fn_302dc, (const hs_function_definition *)&k_hs_fn_302f0, (const hs_function_definition *)&k_hs_fn_30304,
    (const hs_function_definition *)&k_hs_fn_30318, (const hs_function_definition *)&k_hs_fn_30330, (const hs_function_definition *)&k_hs_fn_30344,
    (const hs_function_definition *)&k_hs_fn_30354, (const hs_function_definition *)&k_hs_fn_30374, (const hs_function_definition *)&k_hs_fn_30384,
    (const hs_function_definition *)&k_hs_fn_3039c, (const hs_function_definition *)&k_hs_fn_303ac, (const hs_function_definition *)&k_hs_fn_303c0,
    (const hs_function_definition *)&k_hs_fn_303d0, (const hs_function_definition *)&k_hs_fn_303e4, (const hs_function_definition *)&k_hs_fn_303f8,
    (const hs_function_definition *)&k_hs_fn_30408, (const hs_function_definition *)&k_hs_fn_3041c, (const hs_function_definition *)&k_hs_fn_30430,
    (const hs_function_definition *)&k_hs_fn_30444, (const hs_function_definition *)&k_hs_fn_30458, (const hs_function_definition *)&k_hs_fn_3046c,
    (const hs_function_definition *)&k_hs_fn_30480, (const hs_function_definition *)&k_hs_fn_30494, (const hs_function_definition *)&k_hs_fn_304a8,
    (const hs_function_definition *)&k_hs_fn_304bc, (const hs_function_definition *)&k_hs_fn_304d0, (const hs_function_definition *)&k_hs_fn_304e4,
    (const hs_function_definition *)&k_hs_fn_304f8, (const hs_function_definition *)&k_hs_fn_3050c, (const hs_function_definition *)&k_hs_fn_30520,
    (const hs_function_definition *)&k_hs_fn_30534, (const hs_function_definition *)&k_hs_fn_30550, (const hs_function_definition *)&k_hs_fn_30564,
    (const hs_function_definition *)&k_hs_fn_30578, (const hs_function_definition *)&k_hs_fn_3058c, (const hs_function_definition *)&k_hs_fn_305a0,
    (const hs_function_definition *)&k_hs_fn_305b4, (const hs_function_definition *)&k_hs_fn_305c8, (const hs_function_definition *)&k_hs_fn_305dc,
    (const hs_function_definition *)&k_hs_fn_305f4, (const hs_function_definition *)&k_hs_fn_30608, (const hs_function_definition *)&k_hs_fn_3061c,
    (const hs_function_definition *)&k_hs_fn_30630, (const hs_function_definition *)&k_hs_fn_30644, (const hs_function_definition *)&k_hs_fn_30658,
    (const hs_function_definition *)&k_hs_fn_3066c, (const hs_function_definition *)&k_hs_fn_3067c, (const hs_function_definition *)&k_hs_fn_30690,
    (const hs_function_definition *)&k_hs_fn_306a4, (const hs_function_definition *)&k_hs_fn_306b8, (const hs_function_definition *)&k_hs_fn_306cc,
    (const hs_function_definition *)&k_hs_fn_306e0, (const hs_function_definition *)&k_hs_fn_306f4, (const hs_function_definition *)&k_hs_fn_30708,
    (const hs_function_definition *)&k_hs_fn_3071c, (const hs_function_definition *)&k_hs_fn_3072c, (const hs_function_definition *)&k_hs_fn_3073c,
    (const hs_function_definition *)&k_hs_fn_3074c, (const hs_function_definition *)&k_hs_fn_30764, (const hs_function_definition *)&k_hs_fn_3077c,
    (const hs_function_definition *)&k_hs_fn_30790, (const hs_function_definition *)&k_hs_fn_307a4, (const hs_function_definition *)&k_hs_fn_307b8,
    (const hs_function_definition *)&k_hs_fn_307cc, (const hs_function_definition *)&k_hs_fn_307e0, (const hs_function_definition *)&k_hs_fn_307f0,
    (const hs_function_definition *)&k_hs_fn_30800, (const hs_function_definition *)&k_hs_fn_30818, (const hs_function_definition *)&k_hs_fn_30830,
    (const hs_function_definition *)&k_hs_fn_30848, (const hs_function_definition *)&k_hs_fn_30860, (const hs_function_definition *)&k_hs_fn_30878,
    (const hs_function_definition *)&k_hs_fn_30890, (const hs_function_definition *)&k_hs_fn_308a8, (const hs_function_definition *)&k_hs_fn_308c0,
    (const hs_function_definition *)&k_hs_fn_308d8, (const hs_function_definition *)&k_hs_fn_308f0, (const hs_function_definition *)&k_hs_fn_30908,
    (const hs_function_definition *)&k_hs_fn_30920, (const hs_function_definition *)&k_hs_fn_30938, (const hs_function_definition *)&k_hs_fn_30950,
    (const hs_function_definition *)&k_hs_fn_30968, (const hs_function_definition *)&k_hs_fn_30980, (const hs_function_definition *)&k_hs_fn_30994,
    (const hs_function_definition *)&k_hs_fn_309a8, (const hs_function_definition *)&k_hs_fn_309bc, (const hs_function_definition *)&k_hs_fn_309d0,
    (const hs_function_definition *)&k_hs_fn_309e4, (const hs_function_definition *)&k_hs_fn_309f8, (const hs_function_definition *)&k_hs_fn_30a0c,
    (const hs_function_definition *)&k_hs_fn_30a20, (const hs_function_definition *)&k_hs_fn_30a34, (const hs_function_definition *)&k_hs_fn_30a48,
    (const hs_function_definition *)&k_hs_fn_30a5c, (const hs_function_definition *)&k_hs_fn_30a6c, (const hs_function_definition *)&k_hs_fn_30a80,
    (const hs_function_definition *)&k_hs_fn_30a94, (const hs_function_definition *)&k_hs_fn_30aa8, (const hs_function_definition *)&k_hs_fn_30abc,
    (const hs_function_definition *)&k_hs_fn_30ad0, (const hs_function_definition *)&k_hs_fn_30ae4, (const hs_function_definition *)&k_hs_fn_30af8,
    (const hs_function_definition *)&k_hs_fn_30b08, (const hs_function_definition *)&k_hs_fn_30b18, (const hs_function_definition *)&k_hs_fn_30b2c,
    (const hs_function_definition *)&k_hs_fn_30b40, (const hs_function_definition *)&k_hs_fn_30b54, (const hs_function_definition *)&k_hs_fn_30b68,
    (const hs_function_definition *)&k_hs_fn_30b78, (const hs_function_definition *)&k_hs_fn_30b88, (const hs_function_definition *)&k_hs_fn_30b9c,
    (const hs_function_definition *)&k_hs_fn_30bb0, (const hs_function_definition *)&k_hs_fn_30bc4, (const hs_function_definition *)&k_hs_fn_30bd8,
    (const hs_function_definition *)&k_hs_fn_30bec, (const hs_function_definition *)&k_hs_fn_30c00, (const hs_function_definition *)&k_hs_fn_30c14,
    (const hs_function_definition *)&k_hs_fn_30c28, (const hs_function_definition *)&k_hs_fn_30c3c, (const hs_function_definition *)&k_hs_fn_30c50,
    (const hs_function_definition *)&k_hs_fn_30c64, (const hs_function_definition *)&k_hs_fn_30c78, (const hs_function_definition *)&k_hs_fn_30c8c,
    (const hs_function_definition *)&k_hs_fn_30c9c, (const hs_function_definition *)&k_hs_fn_30cac, (const hs_function_definition *)&k_hs_fn_30cbc,
    (const hs_function_definition *)&k_hs_fn_30ccc, (const hs_function_definition *)&k_hs_fn_30cdc, (const hs_function_definition *)&k_hs_fn_30cf0,
    (const hs_function_definition *)&k_hs_fn_30d04, (const hs_function_definition *)&k_hs_fn_30d18, (const hs_function_definition *)&k_hs_fn_30d2c,
    (const hs_function_definition *)&k_hs_fn_30d40, (const hs_function_definition *)&k_hs_fn_30d54, (const hs_function_definition *)&k_hs_fn_30d64,
    (const hs_function_definition *)&k_hs_fn_30d74, (const hs_function_definition *)&k_hs_fn_30d88, (const hs_function_definition *)&k_hs_fn_30d9c,
    (const hs_function_definition *)&k_hs_fn_30db0, (const hs_function_definition *)&k_hs_fn_30dc4, (const hs_function_definition *)&k_hs_fn_30dd8,
    (const hs_function_definition *)&k_hs_fn_30dec, (const hs_function_definition *)&k_hs_fn_30e00, (const hs_function_definition *)&k_hs_fn_30e14,
    (const hs_function_definition *)&k_hs_fn_30e28, (const hs_function_definition *)&k_hs_fn_30e3c, (const hs_function_definition *)&k_hs_fn_30e50,
    (const hs_function_definition *)&k_hs_fn_30e64, (const hs_function_definition *)&k_hs_fn_30e78, (const hs_function_definition *)&k_hs_fn_30e8c,
    (const hs_function_definition *)&k_hs_fn_30ea0, (const hs_function_definition *)&k_hs_fn_30eb4, (const hs_function_definition *)&k_hs_fn_30ec4,
    (const hs_function_definition *)&k_hs_fn_30ed4, (const hs_function_definition *)&k_hs_fn_30ee8, (const hs_function_definition *)&k_hs_fn_30efc,
    (const hs_function_definition *)&k_hs_fn_30f10, (const hs_function_definition *)&k_hs_fn_30f24, (const hs_function_definition *)&k_hs_fn_30f38,
    (const hs_function_definition *)&k_hs_fn_30f48, (const hs_function_definition *)&k_hs_fn_30f5c, (const hs_function_definition *)&k_hs_fn_30f6c,
    (const hs_function_definition *)&k_hs_fn_30f80, (const hs_function_definition *)&k_hs_fn_30f90, (const hs_function_definition *)&k_hs_fn_30fa4,
    (const hs_function_definition *)&k_hs_fn_30fc0, (const hs_function_definition *)&k_hs_fn_30fdc, (const hs_function_definition *)&k_hs_fn_30fec,
    (const hs_function_definition *)&k_hs_fn_31000, (const hs_function_definition *)&k_hs_fn_31010, (const hs_function_definition *)&k_hs_fn_31020,
    (const hs_function_definition *)&k_hs_fn_31034, (const hs_function_definition *)&k_hs_fn_31048, (const hs_function_definition *)&k_hs_fn_31058,
    (const hs_function_definition *)&k_hs_fn_3106c, (const hs_function_definition *)&k_hs_fn_31080, (const hs_function_definition *)&k_hs_fn_31094,
    (const hs_function_definition *)&k_hs_fn_310ac, (const hs_function_definition *)&k_hs_fn_310c4, (const hs_function_definition *)&k_hs_fn_310e0,
    (const hs_function_definition *)&k_hs_fn_310fc, (const hs_function_definition *)&k_hs_fn_31114, (const hs_function_definition *)&k_hs_fn_3112c,
    (const hs_function_definition *)&k_hs_fn_31140, (const hs_function_definition *)&k_hs_fn_31154, (const hs_function_definition *)&k_hs_fn_31168,
    (const hs_function_definition *)&k_hs_fn_3117c, (const hs_function_definition *)&k_hs_fn_31190, (const hs_function_definition *)&k_hs_fn_311a8,
    (const hs_function_definition *)&k_hs_fn_311b8, (const hs_function_definition *)&k_hs_fn_311c8, (const hs_function_definition *)&k_hs_fn_311d8,
    (const hs_function_definition *)&k_hs_fn_311ec, (const hs_function_definition *)&k_hs_fn_31200, (const hs_function_definition *)&k_hs_fn_31210,
    (const hs_function_definition *)&k_hs_fn_31224, (const hs_function_definition *)&k_hs_fn_31238, (const hs_function_definition *)&k_hs_fn_31248,
    (const hs_function_definition *)&k_hs_fn_31258, (const hs_function_definition *)&k_hs_fn_3126c, (const hs_function_definition *)&k_hs_fn_31280,
    (const hs_function_definition *)&k_hs_fn_31294, (const hs_function_definition *)&k_hs_fn_312a8, (const hs_function_definition *)&k_hs_fn_312b8,
    (const hs_function_definition *)&k_hs_fn_312cc, (const hs_function_definition *)&k_hs_fn_312e0, (const hs_function_definition *)&k_hs_fn_312f4,
    (const hs_function_definition *)&k_hs_fn_31308, (const hs_function_definition *)&k_hs_fn_3131c, (const hs_function_definition *)&k_hs_fn_31330,
    (const hs_function_definition *)&k_hs_fn_31344, (const hs_function_definition *)&k_hs_fn_31358, (const hs_function_definition *)&k_hs_fn_3136c,
    (const hs_function_definition *)&k_hs_fn_31384, (const hs_function_definition *)&k_hs_fn_31398, (const hs_function_definition *)&k_hs_fn_313ac,
    (const hs_function_definition *)&k_hs_fn_313c0, (const hs_function_definition *)&k_hs_fn_313d0, (const hs_function_definition *)&k_hs_fn_313e0,
    (const hs_function_definition *)&k_hs_fn_313f8, (const hs_function_definition *)&k_hs_fn_31410, (const hs_function_definition *)&k_hs_fn_31424,
    (const hs_function_definition *)&k_hs_fn_31438, (const hs_function_definition *)&k_hs_fn_3144c, (const hs_function_definition *)&k_hs_fn_31460,
    (const hs_function_definition *)&k_hs_fn_31474, (const hs_function_definition *)&k_hs_fn_31488, (const hs_function_definition *)&k_hs_fn_3149c,
    (const hs_function_definition *)&k_hs_fn_314b0, (const hs_function_definition *)&k_hs_fn_314c4, (const hs_function_definition *)&k_hs_fn_314d8,
    (const hs_function_definition *)&k_hs_fn_314ec, (const hs_function_definition *)&k_hs_fn_31500, (const hs_function_definition *)&k_hs_fn_31518,
    (const hs_function_definition *)&k_hs_fn_31530, (const hs_function_definition *)&k_hs_fn_31548, (const hs_function_definition *)&k_hs_fn_31560,
    (const hs_function_definition *)&k_hs_fn_31570, (const hs_function_definition *)&k_hs_fn_31580, (const hs_function_definition *)&k_hs_fn_31590,
    (const hs_function_definition *)&k_hs_fn_315a4, (const hs_function_definition *)&k_hs_fn_315b4, (const hs_function_definition *)&k_hs_fn_315cc,
    (const hs_function_definition *)&k_hs_fn_315e4, (const hs_function_definition *)&k_hs_fn_315f8, (const hs_function_definition *)&k_hs_fn_31614,
    (const hs_function_definition *)&k_hs_fn_31624, (const hs_function_definition *)&k_hs_fn_31634, (const hs_function_definition *)&k_hs_fn_31644,
    (const hs_function_definition *)&k_hs_fn_31658, (const hs_function_definition *)&k_hs_fn_3166c, (const hs_function_definition *)&k_hs_fn_31680,
    (const hs_function_definition *)&k_hs_fn_31694, (const hs_function_definition *)&k_hs_fn_316a8, (const hs_function_definition *)&k_hs_fn_316bc,
    (const hs_function_definition *)&k_hs_fn_316d0, (const hs_function_definition *)&k_hs_fn_316e4, (const hs_function_definition *)&k_hs_fn_316f8,
    (const hs_function_definition *)&k_hs_fn_3170c, (const hs_function_definition *)&k_hs_fn_31720, (const hs_function_definition *)&k_hs_fn_31734,
    (const hs_function_definition *)&k_hs_fn_31748, (const hs_function_definition *)&k_hs_fn_31758, (const hs_function_definition *)&k_hs_fn_31768,
    (const hs_function_definition *)&k_hs_fn_3177c, (const hs_function_definition *)&k_hs_fn_31798, (const hs_function_definition *)&k_hs_fn_317ac,
    (const hs_function_definition *)&k_hs_fn_317c0, (const hs_function_definition *)&k_hs_fn_317d4, (const hs_function_definition *)&k_hs_fn_317e8,
    (const hs_function_definition *)&k_hs_fn_317fc, (const hs_function_definition *)&k_hs_fn_31810, (const hs_function_definition *)&k_hs_fn_31828,
    (const hs_function_definition *)&k_hs_fn_3183c, (const hs_function_definition *)&k_hs_fn_31850, (const hs_function_definition *)&k_hs_fn_31860,
    (const hs_function_definition *)&k_hs_fn_31870, (const hs_function_definition *)&k_hs_fn_31880, (const hs_function_definition *)&k_hs_fn_31894,
    (const hs_function_definition *)&k_hs_fn_318a8, (const hs_function_definition *)&k_hs_fn_318bc, (const hs_function_definition *)&k_hs_fn_318cc,
    (const hs_function_definition *)&k_hs_fn_318e0, (const hs_function_definition *)&k_hs_fn_318f4, (const hs_function_definition *)&k_hs_fn_31908,
    (const hs_function_definition *)&k_hs_fn_3191c, (const hs_function_definition *)&k_hs_fn_3192c, (const hs_function_definition *)&k_hs_fn_31940,
    (const hs_function_definition *)&k_hs_fn_31950, (const hs_function_definition *)&k_hs_fn_31964, (const hs_function_definition *)&k_hs_fn_31978,
    (const hs_function_definition *)&k_hs_fn_3198c, (const hs_function_definition *)&k_hs_fn_319a0, (const hs_function_definition *)&k_hs_fn_319b4,
    (const hs_function_definition *)&k_hs_fn_319c8, (const hs_function_definition *)&k_hs_fn_319dc, (const hs_function_definition *)&k_hs_fn_319f0,
    (const hs_function_definition *)&k_hs_fn_31a04, (const hs_function_definition *)&k_hs_fn_31a18, (const hs_function_definition *)&k_hs_fn_31a2c,
    (const hs_function_definition *)&k_hs_fn_31a40, (const hs_function_definition *)&k_hs_fn_31a50, (const hs_function_definition *)&k_hs_fn_31a64,
    (const hs_function_definition *)&k_hs_fn_31a78, (const hs_function_definition *)&k_hs_fn_31a8c, (const hs_function_definition *)&k_hs_fn_31aa0,
    (const hs_function_definition *)&k_hs_fn_31ab4, (const hs_function_definition *)&k_hs_fn_31ac8, (const hs_function_definition *)&k_hs_fn_31adc,
    (const hs_function_definition *)&k_hs_fn_31af0, (const hs_function_definition *)&k_hs_fn_31b00, (const hs_function_definition *)&k_hs_fn_31b14,
    (const hs_function_definition *)&k_hs_fn_31b28, (const hs_function_definition *)&k_hs_fn_31b3c, (const hs_function_definition *)&k_hs_fn_31b50,
    (const hs_function_definition *)&k_hs_fn_31b64, (const hs_function_definition *)&k_hs_fn_31b78, (const hs_function_definition *)&k_hs_fn_31b8c,
    (const hs_function_definition *)&k_hs_fn_31ba0, (const hs_function_definition *)&k_hs_fn_31bb0, (const hs_function_definition *)&k_hs_fn_31bc4,
    (const hs_function_definition *)&k_hs_fn_31bd8, (const hs_function_definition *)&k_hs_fn_31bec, (const hs_function_definition *)&k_hs_fn_31c00,
    (const hs_function_definition *)&k_hs_fn_31c14, (const hs_function_definition *)&k_hs_fn_31c24, (const hs_function_definition *)&k_hs_fn_31c38,
    (const hs_function_definition *)&k_hs_fn_31c4c, (const hs_function_definition *)&k_hs_fn_31c5c, (const hs_function_definition *)&k_hs_fn_31c70,
    (const hs_function_definition *)&k_hs_fn_31c80, (const hs_function_definition *)&k_hs_fn_31c94, (const hs_function_definition *)&k_hs_fn_31ca8,
    (const hs_function_definition *)&k_hs_fn_31cc0, (const hs_function_definition *)&k_hs_fn_31cd4, (const hs_function_definition *)&k_hs_fn_31ce4,
    (const hs_function_definition *)&k_hs_fn_31cf4, (const hs_function_definition *)&k_hs_fn_31d04, (const hs_function_definition *)&k_hs_fn_31d18,
    (const hs_function_definition *)&k_hs_fn_31d2c, (const hs_function_definition *)&k_hs_fn_31d3c, (const hs_function_definition *)&k_hs_fn_31d4c,
    (const hs_function_definition *)&k_hs_fn_31d60, (const hs_function_definition *)&k_hs_fn_31d70, (const hs_function_definition *)&k_hs_fn_31d84,
    (const hs_function_definition *)&k_hs_fn_31d98, (const hs_function_definition *)&k_hs_fn_31da8, (const hs_function_definition *)&k_hs_fn_31dbc,
    (const hs_function_definition *)&k_hs_fn_31dd0, (const hs_function_definition *)&k_hs_fn_31de4, (const hs_function_definition *)&k_hs_fn_31df4,
    (const hs_function_definition *)&k_hs_fn_31e04, (const hs_function_definition *)&k_hs_fn_31e14, (const hs_function_definition *)&k_hs_fn_31e24,
    (const hs_function_definition *)&k_hs_fn_31e34, (const hs_function_definition *)&k_hs_fn_31e48, (const hs_function_definition *)&k_hs_fn_31e5c,
    (const hs_function_definition *)&k_hs_fn_31e70, (const hs_function_definition *)&k_hs_fn_31e80, (const hs_function_definition *)&k_hs_fn_31e94,
    (const hs_function_definition *)&k_hs_fn_31ea8, (const hs_function_definition *)&k_hs_fn_31ebc, (const hs_function_definition *)&k_hs_fn_31ed0,
    (const hs_function_definition *)&k_hs_fn_31ee4, (const hs_function_definition *)&k_hs_fn_31ef8, (const hs_function_definition *)&k_hs_fn_31f0c,
    (const hs_function_definition *)&k_hs_fn_31f20, (const hs_function_definition *)&k_hs_fn_31f30, (const hs_function_definition *)&k_hs_fn_31f44,
    (const hs_function_definition *)&k_hs_fn_31f58, (const hs_function_definition *)&k_hs_fn_31f68, (const hs_function_definition *)&k_hs_fn_31f78,
    (const hs_function_definition *)&k_hs_fn_31f88, (const hs_function_definition *)&k_hs_fn_31f9c, (const hs_function_definition *)&k_hs_fn_31fb0,
    (const hs_function_definition *)&k_hs_fn_31fc4, (const hs_function_definition *)&k_hs_fn_31fd4, (const hs_function_definition *)&k_hs_fn_31fe4,
    (const hs_function_definition *)&k_hs_fn_31ff8, (const hs_function_definition *)&k_hs_fn_3200c, (const hs_function_definition *)&k_hs_fn_32020,
    (const hs_function_definition *)&k_hs_fn_32034, (const hs_function_definition *)&k_hs_fn_32044, (const hs_function_definition *)&k_hs_fn_32058,
    (const hs_function_definition *)&k_hs_fn_3206c, (const hs_function_definition *)&k_hs_fn_32080, (const hs_function_definition *)&k_hs_fn_32094,
    (const hs_function_definition *)&k_hs_fn_320ac, (const hs_function_definition *)&k_hs_fn_320c4, (const hs_function_definition *)&k_hs_fn_320d4,
    (const hs_function_definition *)&k_hs_fn_320e4, (const hs_function_definition *)&k_hs_fn_32100, (const hs_function_definition *)&k_hs_fn_3211c,
    (const hs_function_definition *)&k_hs_fn_32130, (const hs_function_definition *)&k_hs_fn_32144, (const hs_function_definition *)&k_hs_fn_32158,
    (const hs_function_definition *)&k_hs_fn_32170, (const hs_function_definition *)&k_hs_fn_32184, (const hs_function_definition *)&k_hs_fn_32194,
    (const hs_function_definition *)&k_hs_fn_321ac, (const hs_function_definition *)&k_hs_fn_321c0, (const hs_function_definition *)&k_hs_fn_321d4,
    (const hs_function_definition *)&k_hs_fn_321e8, (const hs_function_definition *)&k_hs_fn_321fc, (const hs_function_definition *)&k_hs_fn_32210,
    (const hs_function_definition *)&k_hs_fn_32224, (const hs_function_definition *)&k_hs_fn_32234, (const hs_function_definition *)&k_hs_fn_32248,
    (const hs_function_definition *)&k_hs_fn_32258, (const hs_function_definition *)&k_hs_fn_3226c, (const hs_function_definition *)&k_hs_fn_32280,
    (const hs_function_definition *)&k_hs_fn_32298, (const hs_function_definition *)&k_hs_fn_322ac, (const hs_function_definition *)&k_hs_fn_322c0,
    (const hs_function_definition *)&k_hs_fn_322d4, (const hs_function_definition *)&k_hs_fn_322e8, (const hs_function_definition *)&k_hs_fn_322fc,
    (const hs_function_definition *)&k_hs_fn_32310, (const hs_function_definition *)&k_hs_fn_32324, (const hs_function_definition *)&k_hs_fn_3233c,
    (const hs_function_definition *)&k_hs_fn_32350, (const hs_function_definition *)&k_hs_fn_32364, (const hs_function_definition *)&k_hs_fn_32374,
    (const hs_function_definition *)&k_hs_fn_32388, (const hs_function_definition *)&k_hs_fn_32398, (const hs_function_definition *)&k_hs_fn_323ac,
    (const hs_function_definition *)&k_hs_fn_323c4, (const hs_function_definition *)&k_hs_fn_323d8, (const hs_function_definition *)&k_hs_fn_323ec,
    (const hs_function_definition *)&k_hs_fn_32404, (const hs_function_definition *)&k_hs_fn_32418, (const hs_function_definition *)&k_hs_fn_3242c,
    (const hs_function_definition *)&k_hs_fn_32440, (const hs_function_definition *)&k_hs_fn_32454, (const hs_function_definition *)&k_hs_fn_32464,
    (const hs_function_definition *)&k_hs_fn_32478, (const hs_function_definition *)&k_hs_fn_3248c, (const hs_function_definition *)&k_hs_fn_3249c,
    (const hs_function_definition *)&k_hs_fn_324b0, (const hs_function_definition *)&k_hs_fn_324c4, (const hs_function_definition *)&k_hs_fn_324d8,
    (const hs_function_definition *)&k_hs_fn_324e8, (const hs_function_definition *)&k_hs_fn_324fc, (const hs_function_definition *)&k_hs_fn_3250c,
    (const hs_function_definition *)&k_hs_fn_32520, (const hs_function_definition *)&k_hs_fn_32534, (const hs_function_definition *)&k_hs_fn_32544,
    (const hs_function_definition *)&k_hs_fn_32554, (const hs_function_definition *)&k_hs_fn_32564, (const hs_function_definition *)&k_hs_fn_32574,
    (const hs_function_definition *)&k_hs_fn_32588, (const hs_function_definition *)&k_hs_fn_3259c, (const hs_function_definition *)&k_hs_fn_325b0,
    (const hs_function_definition *)&k_hs_fn_325c4, (const hs_function_definition *)&k_hs_fn_325d8, (const hs_function_definition *)&k_hs_fn_325e8,
    (const hs_function_definition *)&k_hs_fn_325f8, (const hs_function_definition *)&k_hs_fn_3260c, (const hs_function_definition *)&k_hs_fn_32624,
    (const hs_function_definition *)&k_hs_fn_32634,
};

// A predicted campaign game (networking/simulation_campaign_state.h): what a mission's scripts do that the distributed
// simulation does not replicate. The host runs the scripts and sends its calls to these to the clients, who make them
// too. Left out: what only the host may decide (AI, damage, saves, reverts, teleports, the units', weapons', vehicles'
// and devices' own state, which replicates), what returns a value the script reads, and the zone sets, which
// main_switch_zone_set sends because the players' triggers switch them as well.
#include "networking/simulation_campaign_state.h"
const s_campaign_relay_function k_campaign_relay_functions[] = {
    { hs_effect_new_evaluate, _campaign_relay_transient },
    { hs_effect_new_random_evaluate, _campaign_relay_transient },
    { hs_effect_new_at_ai_point_evaluate, _campaign_relay_transient },
    { hs_effect_new_from_object_marker_evaluate, _campaign_relay_transient },
    { hs_effect_new_on_ground_evaluate, _campaign_relay_transient },
    { hs_object_create_evaluate, _campaign_relay_state },
    { hs_object_create_clone_evaluate, _campaign_relay_state },
    { hs_object_create_anew_evaluate, _campaign_relay_state },
    { hs_object_create_if_needed_evaluate, _campaign_relay_state },
    { hs_object_create_containing_evaluate, _campaign_relay_state },
    { hs_object_create_clone_containing_evaluate, _campaign_relay_state },
    { hs_object_create_anew_containing_evaluate, _campaign_relay_state },
    { hs_objects_create_by_name_evaluate, _campaign_relay_state },
    { hs_object_destroy_evaluate, _campaign_relay_local },
    { hs_object_destroy_containing_evaluate, _campaign_relay_state },
    { hs_objects_delete_by_definition_evaluate, _campaign_relay_state },
    { hs_objects_destroy_by_name_evaluate, _campaign_relay_state },
    { hs_object_hide_evaluate, _campaign_relay_state },
    { hs_object_set_lightmap_shadowless_evaluate, _campaign_relay_state },
    { hs_object_set_shadowless_evaluate, _campaign_relay_state },
    { object_scripting_set_function_variable_evaluate, _campaign_relay_state },
    { object_scripting_clear_function_variable_evaluate, _campaign_relay_state },
    { object_scripting_clear_all_function_variables_evaluate, _campaign_relay_state },
    { object_scripting_dynamic_simulation_disable_evaluate, _campaign_relay_state },
    { object_scripting_set_phantom_power_evaluate, _campaign_relay_state },
    { object_scripting_set_shield_effect_evaluate, _campaign_relay_state },
    { object_scripting_set_physics_evaluate, _campaign_relay_state },
    { objects_scripting_attach_evaluate, _campaign_relay_state },
    { objects_scripting_detach_evaluate, _campaign_relay_state },
    { objects_scripting_set_scale_evaluate, _campaign_relay_state },
    { object_cinematic_lod_evaluate, _campaign_relay_state },
    { object_cinematic_collision_evaluate, _campaign_relay_state },
    { object_cinematic_visibility_evaluate, _campaign_relay_state },
    { hs_object_teleport_evaluate, _campaign_relay_local },
    { hs_object_teleport_to_point_evaluate, _campaign_relay_local },
    { hs_object_set_facing_evaluate, _campaign_relay_local },
    { hs_object_set_permutation_evaluate, _campaign_relay_state },
    { hs_object_set_region_state_evaluate, _campaign_relay_state },
    { object_set_always_active_evaluate, _campaign_relay_state },
    { objects_enable_warthog_chaingun_light_evaluate, _campaign_relay_state },
    { scenario_soft_ceiling_enable_evaluate, _campaign_relay_state },
    { physics_constants_reset_evaluate, _campaign_relay_state },
    { physics_constants_set_gravity_halo_relative_evaluate, _campaign_relay_state },
    { global_physics_velocity_frame_set_evaluate, _campaign_relay_state },
    { disable_character_ground_adhesion_forces_evaluate, _campaign_relay_state },
    { breakable_surfaces_enable_evaluate, _campaign_relay_state },
    { breakable_surfaces_reset_evaluate, _campaign_relay_state },
    { lights_enable_evaluate, _campaign_relay_state },
    { game_time_set_rate_scale_evaluate, _campaign_relay_state },
    { main_activate_designer_zone_evaluate, _campaign_relay_state },
    { main_deactivate_designer_zone_evaluate, _campaign_relay_state },
    { main_activate_cinematic_zone_evaluate, _campaign_relay_state },
    { main_enable_cinematic_zone_evaluate, _campaign_relay_state },
    { main_disable_cinematic_zone_evaluate, _campaign_relay_state },
    { scenery_animation_start_evaluate, _campaign_relay_state },
    { scenery_animation_start_loop_evaluate, _campaign_relay_state },
    { scenery_animation_start_relative_evaluate, _campaign_relay_state },
    { scenery_animation_start_relative_loop_evaluate, _campaign_relay_state },
    { scenery_animation_start_at_frame_evaluate, _campaign_relay_state },
    { scenery_animation_start_at_frame_loop_evaluate, _campaign_relay_state },
    { scenery_animation_start_relative_at_frame_evaluate, _campaign_relay_state },
    { scenery_animation_start_idle_evaluate, _campaign_relay_state },
    { unit_scripting_can_blink_evaluate, _campaign_relay_state },
    { unit_scripting_open_evaluate, _campaign_relay_state },
    { unit_scripting_close_evaluate, _campaign_relay_state },
    { unit_scripting_stop_custom_animation_evaluate, _campaign_relay_state },
    { unit_start_user_animation_evaluate, _campaign_relay_state },
    { unit_start_user_animation_loop_evaluate, _campaign_relay_state },
    { unit_start_user_animation_relative_evaluate, _campaign_relay_state },
    { unit_start_user_animation_relative_loop_evaluate, _campaign_relay_state },
    { unit_custom_animation_at_frame_evaluate, _campaign_relay_state },
    { unit_custom_animation_relative_at_frame_evaluate, _campaign_relay_state },
    { object_set_custom_animations_hold_on_last_frame_evaluate, _campaign_relay_state },
    { object_set_custom_animations_prevent_lipsync_head_movement_evaluate, _campaign_relay_state },
    { unit_set_animation_speed_evaluate, _campaign_relay_state },
    { unit_scripting_set_emotion_evaluate, _campaign_relay_state },
    { unit_scripting_set_emotion_by_name_evaluate, _campaign_relay_state },
    { unit_enable_eye_tracking_evaluate, _campaign_relay_state },
    { unit_scripting_set_integrated_flashlight_evaluate, _campaign_relay_state },
    { unit_scripting_lower_weapon_evaluate, _campaign_relay_state },
    { unit_scripting_raise_weapon_evaluate, _campaign_relay_state },
    { unit_set_prefer_tight_camera_track_evaluate, _campaign_relay_state },
    { first_person_weapon_set_custom_animation_evaluate, _campaign_relay_state },
    { first_person_weapon_clear_custom_animation_evaluate, _campaign_relay_state },
    { device_set_position_track_evaluate, _campaign_relay_state },
    { device_set_overlay_track_evaluate, _campaign_relay_state },
    { device_animate_position_evaluate, _campaign_relay_state },
    { device_animate_overlay_evaluate, _campaign_relay_state },
    { flock_start_evaluate, _campaign_relay_state },
    { flock_stop_evaluate, _campaign_relay_state },
    { flock_create_evaluate, _campaign_relay_state },
    { render_texture_camera_set_object_marker_evaluate, _campaign_relay_state },
    { render_texture_camera_set_position_evaluate, _campaign_relay_state },
    { render_texture_camera_set_target_evaluate, _campaign_relay_state },
    { render_texture_camera_position_object_evaluate, _campaign_relay_state },
    { render_texture_camera_target_object_evaluate, _campaign_relay_state },
    { render_texture_camera_set_position_offset_evaluate, _campaign_relay_state },
    { render_texture_camera_on_evaluate, _campaign_relay_state },
    { render_texture_camera_on_with_dynamic_lights_evaluate, _campaign_relay_state },
    { render_texture_camera_off_evaluate, _campaign_relay_state },
    { render_texture_camera_set_aspect_ratio_evaluate, _campaign_relay_state },
    { render_texture_camera_set_resolution_evaluate, _campaign_relay_state },
    { render_texture_camera_render_mode_evaluate, _campaign_relay_state },
    { render_texture_camera_set_field_of_view_degrees_evaluate, _campaign_relay_state },
    { render_texture_camera_set_field_of_view_evaluate, _campaign_relay_state },
    { render_texture_camera_render_lights_evaluate, _campaign_relay_state },
    { render_postprocess_reset_color_tweaking_evaluate, _campaign_relay_state },
    { director_script_camera_evaluate, _campaign_relay_state },
    { scripted_camera_set_absolute_evaluate, _campaign_relay_state },
    { scripted_camera_set_evaluate, _campaign_relay_state },
    { scripted_camera_set_animation_evaluate, _campaign_relay_state },
    { scripted_camera_set_animation_relative_object_evaluate, _campaign_relay_state },
    { scripted_camera_set_animation_with_speed_evaluate, _campaign_relay_state },
    { scripted_camera_set_animation_relative_with_speed_evaluate, _campaign_relay_state },
    { scripted_camera_set_animation_relative_with_looping_evaluate, _campaign_relay_state },
    { scripted_camera_set_animation_relative_fraction_evaluate, _campaign_relay_state },
    { scripted_camera_set_animation_relative_evaluate, _campaign_relay_state },
    { scripted_camera_set_first_person_evaluate, _campaign_relay_state },
    { scripted_camera_set_cinematic_evaluate, _campaign_relay_state },
    { scripted_camera_set_cinematic_scene_evaluate, _campaign_relay_state },
    { scripted_camera_set_field_of_view_evaluate, _campaign_relay_state },
    { cinematic_camera_set_easing_in_evaluate, _campaign_relay_state },
    { cinematic_camera_set_easing_out_evaluate, _campaign_relay_state },
    { scripted_camera_set_pan_evaluate, _campaign_relay_state },
    { scripted_camera_pan_evaluate, _campaign_relay_state },
    { observer_block_for_one_frame_evaluate, _campaign_relay_transient },
    { camera_render_main_camera_to_texture_camera_evaluate, _campaign_relay_state },
    { game_pvs_scripted_set_object_evaluate, _campaign_relay_state },
    { game_pvs_scripted_set_camera_point_evaluate, _campaign_relay_state },
    { game_pvs_scripted_clear_evaluate, _campaign_relay_state },
    { player_control_unzoom_all_evaluate, _campaign_relay_transient },
    { player_input_enable_evaluate, _campaign_relay_state },
    { player_input_mostly_inhibit_evaluate, _campaign_relay_state },
    { player_input_inhibit_evaluate, _campaign_relay_state },
    { player_input_set_flag78_evaluate, _campaign_relay_state },
    { scripted_player_control_set_camera_control_evaluate, _campaign_relay_state },
    { player0_set_pitch_evaluate_hs, _campaign_relay_transient },
    { player1_set_pitch_evaluate, _campaign_relay_transient },
    { player2_set_pitch_evaluate, _campaign_relay_transient },
    { player3_set_pitch_evaluate, _campaign_relay_transient },
    { player_control_set_scripted_look_primary_evaluate, _campaign_relay_state },
    { player_control_set_scripted_look_secondary_evaluate, _campaign_relay_state },
    { player_control_clear_scripted_look_evaluate, _campaign_relay_state },
    { player_control_fade_out_evaluate, _campaign_relay_state },
    { player_control_fade_in_evaluate, _campaign_relay_state },
    { player_control_set_fade_evaluate, _campaign_relay_state },
    { player_control_lock_gaze_evaluate, _campaign_relay_state },
    { player_control_unlock_gaze_evaluate, _campaign_relay_state },
    { game_can_use_flashlights_set_evaluate, _campaign_relay_state },
    { game_set_coop_player_mapping_evaluate, _campaign_relay_state },
    { player_training_show_scripted_training_text_evaluate, _campaign_relay_state },
    { player_training_set_scripted_training_text_evaluate, _campaign_relay_state },
    { player_training_enable_scripted_evaluate, _campaign_relay_state },
    { player_training_activate_flashlight_evaluate, _campaign_relay_transient },
    { player_training_activate_crouch_evaluate, _campaign_relay_transient },
    { player_training_activate_stealth_evaluate, _campaign_relay_transient },
    { player_training_activate_jump_evaluate, _campaign_relay_transient },
    { input_feedback_suppress_evaluate, _campaign_relay_state },
    { scripted_player_effect_screen_fade_in_evaluate, _campaign_relay_state },
    { scripted_player_effect_screen_fade_out_evaluate, _campaign_relay_state },
    { scripted_player_effect_set_translation_evaluate, _campaign_relay_state },
    { scripted_player_effect_set_rotation_evaluate, _campaign_relay_state },
    { scripted_player_effect_set_rumble_evaluate, _campaign_relay_state },
    { scripted_player_effect_start_evaluate, _campaign_relay_state },
    { scripted_player_effect_stop_evaluate, _campaign_relay_state },
    { cinematic_start_evaluate, _campaign_relay_state },
    { cinematic_stop_evaluate, _campaign_relay_state },
    { cinematic_skip_start_evaluate, _campaign_relay_state },
    { cinematic_skip_stop_evaluate, _campaign_relay_state },
    { cinematic_show_letterbox_evaluate, _campaign_relay_state },
    { cinematic_show_letterbox_immediate_evaluate, _campaign_relay_state },
    { cinematic_set_title_evaluate, _campaign_relay_transient },
    { cinematic_set_title_delayed_evaluate, _campaign_relay_transient },
    { cutscene_title_show_evaluate, _campaign_relay_transient },
    { cinematic_scripting_suppress_bsp_object_creation_evaluate, _campaign_relay_state },
    { hs_subtitle_evaluate, _campaign_relay_transient },
    { cinematic_set_evaluate, _campaign_relay_state },
    { cinematic_set_shot_evaluate, _campaign_relay_state },
    { cinematic_set_early_exit_evaluate, _campaign_relay_state },
    { cinematic_set_active_camera_evaluate, _campaign_relay_state },
    { director_setup_flying_camera_at_scenario_point_evaluate, _campaign_relay_state }, // a cutscene's anchor object
    { cinematic_object_create_from_cinematic_scene_evaluate, _campaign_relay_state },
    { cinematic_object_destroy_evaluate, _campaign_relay_state },
    { cinematic_destroy_evaluate, _campaign_relay_state },
    { cinematic_scene_start_evaluate, _campaign_relay_state },
    { cinematic_reset_object_groups_evaluate, _campaign_relay_state },
    { cinematic_apply_item_evaluate, _campaign_relay_state },
    { cinematic_lighting_clear_evaluate, _campaign_relay_state },
    { cinematic_object_attach_lighting_evaluate, _campaign_relay_state },
    { cinematic_lighting_clear_object_evaluate, _campaign_relay_state },
    { cinematic_lighting_rebuild_all_evaluate, _campaign_relay_state },
    { cinematic_screen_fade_out_evaluate, _campaign_relay_state },
    { cinematic_object_create_from_scene_evaluate, _campaign_relay_state },
    { cinematic_object_start_animation_evaluate, _campaign_relay_state },
    { cinematic_scene_object_hide_evaluate, _campaign_relay_state },
    { cinematic_start_effect_evaluate, _campaign_relay_transient },
    { cinematic_start_shot_sound_evaluate, _campaign_relay_transient },
    { cinematic_play_dialogue_evaluate, _campaign_relay_transient },
    { ai_play_line_on_object_evaluate, _campaign_relay_transient },
    { cinematic_scene_object_create_with_name_animation_evaluate, _campaign_relay_state },
    { cinematic_scene_object_create_with_animation_evaluate, _campaign_relay_state },
    { cinematic_scene_object_create_with_name_evaluate, _campaign_relay_state },
    { cinematic_scene_object_create_evaluate, _campaign_relay_state },
    { cinematic_start_screen_effect_evaluate, _campaign_relay_state },
    { cinematic_create_and_attach_players_weapon_evaluate, _campaign_relay_state },
    { cinematic_move_attached_objects_evaluate, _campaign_relay_state },
    { cinematic_outro_start_evaluate, _campaign_relay_state },
    { cinematic_reset_evaluate, _campaign_relay_state },
    { game_set_map_completed_evaluate, _campaign_relay_state },
    { game_clear_map_completed_evaluate, _campaign_relay_state },
    { game_unlock_maps_after_won_evaluate, _campaign_relay_state },
    { scripting_grant_achievement_by_name_evaluate, _campaign_relay_transient },
    { campaign_metagame_grant_profile_achievement_evaluate, _campaign_relay_transient },
    { campaign_metagame_set_enabled_evaluate, _campaign_relay_state },
    { user_interface_objectives_clear_evaluate, _campaign_relay_state },
    { user_interface_primary_objectives_show_up_to_evaluate, _campaign_relay_state },
    { user_interface_primary_objectives_finish_up_to_evaluate, _campaign_relay_state },
    { user_interface_secondary_objective_show_evaluate, _campaign_relay_state },
    { user_interface_secondary_objective_finish_evaluate, _campaign_relay_state },
    { user_interface_secondary_objective_make_unavailable_evaluate, _campaign_relay_state },
    { scripted_sound_trigger_evaluate, _campaign_relay_transient },
    { scripted_sound_new_evaluate, _campaign_relay_transient },
    { scripted_sound_new_cutscene_evaluate, _campaign_relay_transient },
    { scripted_sound_new_with_effect_evaluate, _campaign_relay_transient },
    { scripted_sound_new_with_subtitle_evaluate, _campaign_relay_transient },
    { scripted_sound_stop_evaluate, _campaign_relay_state },
    { scripted_music_stop_all, _campaign_relay_state },
    { scripting_game_sound_suppress_ambience_update_on_revert_evaluate, _campaign_relay_state },
    { scripted_sound_new_3d_evaluate, _campaign_relay_transient },
    { scripted_sound_mark_as_outro_evaluate, _campaign_relay_transient },
    { scripted_looping_sound_start_evaluate, _campaign_relay_state },
    { scripted_looping_sound_start_with_effect_evaluate, _campaign_relay_state },
    { scripted_looping_sound_stop_evaluate, _campaign_relay_state },
    { scripted_looping_sound_stop_immediately_evaluate, _campaign_relay_state },
    { scripted_looping_sound_set_scale_evaluate, _campaign_relay_state },
    { scripted_looping_sound_set_alternate_evaluate, _campaign_relay_state },
    { scripting_sound_class_set_gain_evaluate, _campaign_relay_state },
    { scripting_sound_class_set_gain_db_evaluate, _campaign_relay_state },
    { scripting_sound_class_enable_ducker_evaluate, _campaign_relay_state },
    { scripted_game_sound_player_effects_set_global_effect_evaluate, _campaign_relay_state },
    { scripted_game_sound_player_effects_set_global_effect_scale_evaluate, _campaign_relay_state },
    { scripting_game_sound_set_global_environment_evaluate, _campaign_relay_state },
    { scripting_game_sound_enable_ambience_details_evaluate, _campaign_relay_state },
    { sound_set_voice_gain_evaluate, _campaign_relay_state },
    { chud_add_scripted_navpoint_evaluate, _campaign_relay_state },
    { chud_remove_scripted_navpoint_evaluate, _campaign_relay_state },
    { chud_texture_cam_set_evaluate, _campaign_relay_state },
    { chud_cinematic_start_evaluate, _campaign_relay_transient },
    { chud_dispose_cinematic_evaluate, _campaign_relay_state },
    { chud_set_navpoints_active_evaluate, _campaign_relay_state },
    { chud_scripting_show_evaluate, _campaign_relay_state },
    { chud_scripting_show_weapon_stats_evaluate, _campaign_relay_state },
    { chud_scripting_show_crosshair_evaluate, _campaign_relay_state },
    { chud_scripting_show_shield_evaluate, _campaign_relay_state },
    { chud_scripting_show_grenades_evaluate, _campaign_relay_state },
    { chud_scripting_show_messages_evaluate, _campaign_relay_state },
    { chud_scripting_show_motion_sensor_evaluate, _campaign_relay_state },
    { chud_scripting_show_spike_grenades_evaluate, _campaign_relay_state },
    { chud_scripting_show_fire_grenades_evaluate, _campaign_relay_state },
    { chud_scripting_set_fade_evaluate, _campaign_relay_state },
    { bink_play_by_index_evaluate, _campaign_relay_transient },
    { bink_play_evaluate, _campaign_relay_transient },
    { bink_play_credits_evaluate, _campaign_relay_transient },
    { bink_play_credits_skippable_evaluate, _campaign_relay_transient },
    { bink_play_index_raw_evaluate, _campaign_relay_transient },
    { bink_stop_evaluate, _campaign_relay_state },
    { effect_render_set_camera_relative_evaluate, _campaign_relay_state },
    { effect_render_set_flag0_evaluate, _campaign_relay_state },
    { effect_render_set_first_person_hidden_evaluate, _campaign_relay_state },
    { effect_render_set_flag2_evaluate, _campaign_relay_state },
    { effect_render_enable_evaluate, _campaign_relay_state },
    { vehicle_enable_ghost_effects_evaluate, _campaign_relay_state },
    { hs_interpolator_start_evaluate, _campaign_relay_state },
    { hs_interpolator_start_smooth_evaluate, _campaign_relay_state },
    { hs_interpolator_stop_evaluate, _campaign_relay_state },
    { hs_interpolator_restart_evaluate, _campaign_relay_state },
    { hs_interpolator_set_current_value_evaluate, _campaign_relay_state },
    { hs_interpolator_stop_all_evaluate, _campaign_relay_state },
    { hs_interpolator_restart_all_evaluate, _campaign_relay_state },
    { hs_interpolator_flip_last_interpolator_evaluate, _campaign_relay_state },
    { render_enable_camera_fx_evaluate, _campaign_relay_state },
    { render_set_exposure_full_evaluate, _campaign_relay_state },
    { render_set_exposure_evaluate, _campaign_relay_state },
    { render_animate_exposure_evaluate, _campaign_relay_state },
    { render_autoexposure_instant_evaluate, _campaign_relay_state },
    { render_set_exposure_scale_evaluate, _campaign_relay_state },
    { render_enable_depth_of_field_evaluate, _campaign_relay_state },
    { render_animate_depth_of_field_evaluate, _campaign_relay_state },
    { render_set_depth_of_field_evaluate, _campaign_relay_state },
    { render_animate_depth_of_field_blur_evaluate, _campaign_relay_state },
    { hs_disable_cinematic_lightmap_shadow_evaluate, _campaign_relay_state },
    { hs_enable_cinematic_lightmap_shadow_evaluate, _campaign_relay_state },
    { 0, 0 }
};
const long k_campaign_relay_function_table_count = sizeof(hs_function_table) / sizeof(hs_function_table[0]);

#endif
