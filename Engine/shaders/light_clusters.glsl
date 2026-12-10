// Clustered lights (LightClusters.h). The including shader defines MH_CLUSTER_WORD(index)
// as the 32-bit word at that index of the grid, and MAX_LIGHTS.
// mhClusterLookup finds the cluster of a pixel. Then mhClusterLightCount() lights are read
// with mhClusterLight(k): the directional lights first, then the lights of the cluster.

int mhClusterGlobalBase = 0;
int mhClusterGlobalCount = 0;
int mhClusterListBase = 0;
int mhClusterListCount = 0;

// uv has y growing down the screen: (ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5).
void mhClusterLookup(vec2 uv, vec3 worldPos)
{
    int cols = int(MH_CLUSTER_WORD(0));
    int rows = int(MH_CLUSTER_WORD(1));
    int slices = int(MH_CLUSTER_WORD(2));
    vec4 plane = vec4(
        uintBitsToFloat(MH_CLUSTER_WORD(4)),
        uintBitsToFloat(MH_CLUSTER_WORD(5)),
        uintBitsToFloat(MH_CLUSTER_WORD(6)),
        uintBitsToFloat(MH_CLUSTER_WORD(7)));
    float zNear = uintBitsToFloat(MH_CLUSTER_WORD(8));
    float scale = uintBitsToFloat(MH_CLUSTER_WORD(9));
    float depth = -(dot(plane.xyz, worldPos) + plane.w);
    int slice = 0;
    if (depth > zNear)
    {
        slice = clamp(int(log(depth / zNear) * scale), 0, slices - 1);
    }
    ivec2 cell = clamp(ivec2(uv * vec2(float(cols), float(rows))), ivec2(0), ivec2(cols - 1, rows - 1));
    int cluster = (slice * rows + cell.y) * cols + cell.x;
    mhClusterGlobalCount = int(MH_CLUSTER_WORD(3));
    mhClusterGlobalBase = int(MH_CLUSTER_WORD(10));
    mhClusterListBase = int(MH_CLUSTER_WORD(16 + cluster * 2));
    mhClusterListCount = int(MH_CLUSTER_WORD(17 + cluster * 2));
}

int mhClusterLightCount()
{
    return mhClusterGlobalCount + mhClusterListCount;
}

int mhClusterLight(int k)
{
    int word = k < mhClusterGlobalCount ? mhClusterGlobalBase + k : mhClusterListBase + k - mhClusterGlobalCount;
    return min(int(MH_CLUSTER_WORD(word)), MAX_LIGHTS - 1);
}
