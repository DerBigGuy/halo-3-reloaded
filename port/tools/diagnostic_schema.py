"""Stable H3DX v1 dictionary. The CI contract compares every ID with the native recorder."""

ROWS = """BOOT permission platform cpu overflow
MAIN
RETURN exit
EXIT exit
SETTINGS setting
BUILD version_hash total_mb available_mb wire
MEMORY total_mb available_mb
WINDOW mode cap vsync custom
DISPLAY width height scale fifo
GPU vendor device driver api
FRAME gap_us phase mode map
GPU_TIME us allocations reused failures
PIPELINE count us over2ms unused
PRESENT frame acquired fifo immediate
GPU_ERROR stage code frame fifo
AUDIO stage device_or_deficit_or_attempts samples_or_channels channels
VOICE direction packets accepted
INPUT elapsed_ms polls max_ms
DEVICE user connected pad keyboard
BIND action slot conflict cleared
SESSION stage status_or_world flags_or_authority local
SEARCH status procedure users count
JOIN stage status count conflict
RELAY stage ready pending missed
INVITE stage status accepted
LIVE method status elapsed_ms retry
TRANSFER category slot status
WORLD mode map tick
TICK worst_ms frames_or_marker over50_or_world elapsed_or_state
PEER peers ping_ms jitter_ms loss_permille
CORRECTION context result position predicted
PREDICTION update valid_mask prediction_mask actions
SYNC saturated backoff throttles warps
COOP stage predicted_or_hitches_or_elapsed authority_or_stalls_or_ticks map_or_worst_or_stalled
CHECKPOINT stage state_or_index elapsed_ticks_or_flags cinematic_or_active
SCRIPT type script deterministic thread_created
STREAM error bytes logical timeout
MAP map mode simulation tick_rate
UI stage screen window valid
STORAGE operation status bytes us
SAVE stage slot count_or_success expected_or_flags
PROGRESS stage map_or_achievement difficulty_or_allowed forced
SPAWN player result position rotation
DEATH player unit respawn_ticks
OBJECTIVE stage player delta_or_task weight
VEHICLE stage object seat_or_immediate result_or_player
MOVEMENT stage object result_or_action takeoff
COLLISION object other speed_x100 collision
WEAPON player_and_shot kind target error
DAMAGE player_and_shot victim kind delay_ticks
BOT bot skill mode intent
ROUTE bot source waypoint goal
TEAM bot role shared coach
COMBAT bot reason enemy trigger
FAILURE kind slot_or_reason detail1 detail2
TRIGGER report barrel projectiles forced
PROJECTILE report collision continuing shot
RESOLUTION player_and_shot kind state victim
TEMPER bot bold_x100 flank_x100 team_x100
TRAVERSAL outcome player source_or_type goal_or_reason
MATCH engine winner end_game condition
REPLICATION fired host_generated predicted projectiles
INTERACTION player type requested_seat seat
CLOCK tick update mode map
RECOVERY state exit fault overflow
INCIDENT sequence code severity age_ms
ALLOCATION kind success size_or_code detail
DEVICE_MEMORY heap capacity_mb used_mb budget_mb
RENDERER renderer width height scale
PASS frame ordinal flags cpu_us
GRAPHICS antialiasing fifo xenos stats_window
LOAD elapsed_ms delivered length error
PACING interval_us
INPUT_TIME submit_to_present_us poll_to_submit_us frame
PAD stage preset looking magnitude2_x1000
MOUSE stage dt_ms counts_or_missing scale_or_magnitude2
ASSIST user primary_x1000 secondary_x1000 tertiary_x1000
REJECT kind player buttons triggers
LOCAL_MOTION player x_x100 y_x100 z_x100
SPEED player vx_x100 vy_x100 vz_x100
CONTROL player move_x_x1000 move_y_x1000 object_and_source
CONTACT component nx_x1000 ny_x1000 nz_x1000
SURFACE component friction_x1000 applied flags
TRAIT player speed_x1000 gravity_x1000 seat
DRIVE object grounded antigravity flags
WHEEL object suspension weight
IMPULSE object relative_x100 has_limit limit_x100
TELEPORT player teleported source
BOT_VIEW bot subject known age_ticks
CHOICE bot selected best reason
CANDIDATE identity base lean score
GOAL bot kind target emergency
PATH bot cursor length waypoint
GRAPH nodes specials cause bot
LINK source dest added nodes
SIGHT bot subject source place
PLAN bot kind reason task
COMMIT bot mode holding routed
PARTICIPANT match_lo match_hi map simulation
PACKET delta ack_range new_packet sequence_bits
CHANNEL event bytes rtt_ms attached
POSITION object context error_x1000 warp
ENTITY index update_mask interval_ms fatal
ARRIVAL entity decode_to_consume_us has_control
MIGRATE status
DISCONNECT reason silent_ms
LINK_STATE path result bytes relay
CHECKSUM update tick_or_reason digest_or_world failure
MISSION map insertion difficulty zone
ENCOUNTER squad objective active assigned
VOLUME volume inside target group
SCRIPT_ERROR type script deterministic failed
RESTORE index reverted flags storage
MODE engine round index teams
SCORE round winner score teams
EQUIPMENT player weapon primary_mask backpack_mask
AIM report zoom target error_x1000000
BURST report shot firing_error_x10000 spread_x1000000
CAPTURE stage value1 value2 value3
UPLOAD category attempt status bytes
QUALITY written dropped bytes timeline_bytes
BLOCK stage checkpoint flags
THREAD phase elapsed_ms tick presents
VERIFY update local_tick_or_count digest flags
SUPPORT pair vx_x100 vy_x100 vz_x100
ASSIST_DELTA user scale_x1000 yaw_x1000000 pitch_x1000000
GPU_PASS frame kind_hash draws gpu_us""".splitlines()
FIELDS = {name: labels for name, *labels in (row.split() for row in ROWS)}
EVENTS = ("", *FIELDS)
METRICS = """PRESENT FRAME_16 FRAME_33 FRAME_50 FRAME_100 FRAME_250
FRAME_WORST_US GPU_WORST_US SHADER_BUILDS GPU_ERRORS AUDIO_UNDERRUNS VOICE_PACKETS
VOICE_DROPS INPUT_POLLS INPUT_SUBMITS INPUT_MAX_MS GAME_TICKS SIM_MAX_MS
NETWORK_SAMPLES PING_MAX JITTER_MAX LOSS_MAX POSITION_UPDATES WARPS
STALLS JOINS SEARCHES HTTP_ERRORS MAP_LOADS CHECKPOINTS
STREAM_FAILURES STORAGE_ERRORS SAVES UI_CHANGES SPAWNS DEATHS
JUMPS LANDINGS VEHICLE_TICKS SHOTS HITS BOT_ACTIONS
BOT_FAILURES TELEMETRY_ERRORS RECORD_DROPS DEVICE_CHANGES FRAME_OVER250 GPU_ALLOC_FAILURES
JUMP_REQUESTS QUEUE_REJECTIONS COLLISIONS ROUND_ENDS CANCELLED_SAVES SCRIPT_FAILURES
CROSSINGS CROSS_LANDED CROSS_FAILED FRAME_GAPS PROJECTILE_STEPS PROJECTILE_CONTACTS
TRIGGER_EVENTS INPUT_BLOCKED RECORD_OMISSIONS MEMORY_FAILURES STREAM_MAX_MS STREAM_READS
INPUT_PRESENT_MAX_US PACKET_REORDERS PACKET_LATE PACKET_LOSS REPLICATION_MAX_MS INPUT_ARRIVAL_MAX_MS
MIGRATIONS DISCONNECTS CHECKSUM_ERRORS TRIGGER_VOLUMES ENCOUNTERS RECORD_ATTEMPTS
RECORD_COMPLETE UPLOAD_ATTEMPTS UPLOAD_SUCCESS UPLOAD_FAILED UPLOAD_RETRIED GAME_ALLOC_KIB
GAME_FREE_KIB STORAGE_MAX_US PIPELINE_MAX_US CAPTURE_SAMPLES CAPTURE_US CAPTURE_WORST_US
INCIDENTS INCIDENTS_SUPPRESSED INCIDENTS_REPLACED GPU_PASS_WORST_US ASSIST_ADJUSTMENTS VERIFICATIONS""".split()

# Each event has one primary domain. Additional cross-domain joins use session, match and tick.
DOMAINS = {
    "match_results": "MATCH SCORE SPAWN DEATH",
    "bot_navigation": "ROUTE TRAVERSAL PATH GRAPH LINK",
    "bot_combat": "BOT COMBAT BOT_VIEW SIGHT",
    "bot_decisions": "CHOICE CANDIDATE GOAL PLAN COMMIT",
    "bot_personality_teamwork": "TEMPER TEAM",
    "hit_registration": "WEAPON DAMAGE PROJECTILE RESOLUTION REPLICATION",
    "movement": "LOCAL_MOTION SPEED CONTROL MOVEMENT TRAIT TELEPORT",
    "weapons": "TRIGGER AIM BURST EQUIPMENT",
    "objectives": "MODE OBJECTIVE INTERACTION",
    "vehicles": "VEHICLE DRIVE WHEEL",
    "physics": "CONTACT SURFACE COLLISION IMPULSE SUPPORT",
    "network": "PEER CORRECTION PREDICTION SYNC CLOCK PARTICIPANT PACKET CHANNEL POSITION ENTITY ARRIVAL LINK_STATE",
    "sessions": "SESSION SEARCH JOIN RELAY INVITE LIVE MIGRATE DISCONNECT",
    "campaign_coop": "COOP CHECKPOINT SCRIPT CHECKSUM VERIFY MISSION ENCOUNTER VOLUME SCRIPT_ERROR RESTORE BLOCK",
    "graphics": "PIPELINE PRESENT GPU_ERROR RENDERER PASS GPU_PASS GRAPHICS",
    "performance": "FRAME GPU_TIME TICK WORLD STREAM LOAD MAP",
    "audio_voice": "AUDIO VOICE",
    "input": "INPUT DEVICE BIND INPUT_TIME PAD MOUSE ASSIST ASSIST_DELTA REJECT PACING",
    "ui": "SETTINGS UI",
    "saves_progression": "STORAGE SAVE PROGRESS",
    "stability": "BOOT MAIN RETURN EXIT RECOVERY THREAD FAILURE ALLOCATION",
    "hardware": "BUILD MEMORY WINDOW DISPLAY GPU DEVICE_MEMORY",
    "collection": "TRANSFER INCIDENT CAPTURE UPLOAD QUALITY",
}
DOMAIN = {event: domain for domain, names in DOMAINS.items() for event in names.split()}
STATES = ("", "active", "normal", "exit", "fault", "watchdog", "revoked", "interrupted")
PLATFORMS = ("", "windows", "linux", "macos")
HISTOGRAM_US = (4000, 6000, 8000, 10000, 12000, 14000, 15000, 16667, 18000, 20000, 22000,
                24000, 27000, 30000, 33334, 36000, 40000, 45000, 50000, 58000, 66667, 75000,
                83334, 100000, 116667, 133334, 166667, 200000, 250000, 500000, 1000000)
