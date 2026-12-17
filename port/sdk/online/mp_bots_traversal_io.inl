// Optional trailing data on a baked map. Old maps end at the surface chunk.
// No transient block, combat knowledge or player data goes into this block.
struct s_lane_disk {
    s_nav_special edge;
    float runway, width, speed;
};
static_assert(sizeof(s_lane_disk)==44, "Unexpected traversal format");
static const unsigned int k_lane_magic = 0x31565254; // TRV1

static unsigned int nav_lane_write(unsigned char *dest, unsigned int capacity, int nodes)
{
    if (capacity < 8 || !g_nav_lanes.complete)
        return 0;
    unsigned int n = 0;
    for (int i = 1; i <= g_nav_lanes.count; ++i) {
        const auto &l = g_nav_lanes.lanes[i];
        if (l.edge.from >= nodes || l.edge.to >= nodes || !nav_lane_node(l.edge.from) || !nav_lane_node(l.edge.to))
            continue;
        if (n >= (capacity - 8) / sizeof(s_lane_disk))
            return 0;
        s_lane_disk row = {l.edge, l.runway, l.width, l.min_speed};
        row.edge.pad[0] = l.crouch;
        row.edge.pad[1] = (unsigned char)l.walk_obstructed;
        memcpy(dest + 8 + n * sizeof(row), &row, sizeof(row));
        ++n;
    }
    memcpy(dest, &k_lane_magic, 4);
    memcpy(dest + 4, &n, 4);
    return (unsigned int)(8 + n * sizeof(s_lane_disk));
}

static bool nav_lane_read(const unsigned char *p, unsigned int bytes)
{
    if (bytes < 8 || g_nav_lanes.count)
        return false;
    unsigned int magic, n;
    memcpy(&magic, p, 4);
    memcpy(&n, p + 4, 4);
    if (magic != k_lane_magic || n > k_nav_lane_limit || bytes != 8 + n * sizeof(s_lane_disk))
        return false;
    for (unsigned int i = 0; i < n; ++i) {
        s_lane_disk row;
        memcpy(&row, p + 8 + sizeof(row) * i, sizeof(row));
        const auto &e = row.edge;
        if (e.kind == _nav_special_gap && e.pad[0] <= 1 && e.pad[1] <= 1)
            nav_discovery_offer(e.from, e.to, e.takeoff, e.land, row.runway, row.width, row.speed, e.pad[0] != 0, e.pad[1] != 0);
        if (g_nav_lanes.count != (int)i + 1) {
            nav_lanes_clear();
            return false;
        }
    }
    g_nav_lanes.complete = true;
    return true;
}
