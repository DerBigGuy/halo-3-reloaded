static int team_task_key(const s_director_order &order)
{
    return 300 + order.role*16 + order.slot;
}

// Translate the assignment once. Individual CTF/Assault choosers are the
// fallback when the board is absent. They cannot reclaim a reserved job.
static bool team_bind(const s_team_job &job, const c_area *defuse,
    const real_point3d &escape, long quarry_unit, s_bot_task &task)
{
    const int role = job.order.role;
    if (role == _dir_free || role == _dir_carry) return false;
    const real_point3d &pos = job.order.target;
    switch (role) {
    case _dir_return:
    case _dir_defuse:
        if (role == _dir_defuse && !defuse) return false;
        obj_task(&task, _bot_task_stand, 2, pos);
        task.area = role == _dir_defuse ? defuse : nullptr;
        task.radius = 0.45f;
        task.object_index = job.object;
        break;
    case _dir_recover:
        obj_task(&task, _bot_task_take, 2, pos);
        task.object_index = job.object;
        break;
    case _dir_intercept:
        if (job.subject < 0 || job.subject >= 16 || quarry_unit == NONE) return false;
        obj_task(&task, _bot_task_hunt, 2, pos);
        task.player_abs = job.subject;
        task.object_index = quarry_unit;
        task.dest = escape;
        task.has_dest = true;
        break;
    case _dir_search:
        // Search a place. No hidden carrier identity or weapon handle is a target.
        obj_task(&task, _bot_task_guard, 2, pos);
        task.radius = 2.0f;
        break;
    case _dir_help: case _dir_anchor: case _dir_cover: case _dir_cutoff: case _dir_regroup:
        obj_task(&task, _bot_task_guard, 1, pos);
        task.radius = role == _dir_anchor ? 6.0f : role == _dir_regroup ? 2.5f : 3.5f;
        break;
    default:
        obj_task(&task, _bot_task_escort, (role == _dir_screen || role == _dir_support) ? 2 : 1, pos);
        task.has_dest = true;
        task.radius = role == _dir_support ? 3.0f : 4.0f;
        break;
    }
    task.directed = true;
    task.key = team_task_key(job.order);
    return true;
}
