// ============================================================================
//  Backrooms Demo —— 程序化生成的“后室”第一人称场景
//  C++ / OpenGL 3.3 Core / GLAD / GLFW / GLM
//  说明：
//   * 场景几何全部由代码生成，没有任何外部模型/图片/音频
//   * 贴图（墙纸、地毯、天花板、荧光灯、人影）全部由算法在运行时生成
//   * 顶点/片元着色器为独立的 .vert/.frag 文件，运行期从磁盘读取
// ============================================================================

#include <glad/glad.h>
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include "Camera.h"
#include "Shader.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
//  场景常量
// ---------------------------------------------------------------------------
static const int   MW = 27;            // 网格列数（奇数，保证迷宫结构）
static const int   MH = 27;            // 网格行数
static const float CELL = 1.6f;        // 单格边长（米）
static const float WALL_H = 3.0f;      // 层高（米）
static const float EYE_H = 1.62f;      // 视点高度
static const float PLAYER_R = 0.30f;   // 碰撞半径
static const int   MAX_LIGHTS = 12;    // 着色器一次能处理的最大点光源数
static const float FOG_DENSITY = 0.038f;

static const glm::vec3 FOG_COLOR = glm::vec3(0.105f, 0.098f, 0.078f);

// ---------------------------------------------------------------------------
//  基础数据
// ---------------------------------------------------------------------------
struct Vertex
{
    glm::vec3 p;
    glm::vec3 n;
    glm::vec2 uv;
};

struct Light
{
    glm::vec3 pos;
    glm::vec3 color;
    float     range;
    float     base;    // 基础强度
    bool      bad;     // 坏灯（极暗、偶尔闪）
    float     phase;   // 闪烁相位
};

static std::vector<char>  gCells;        // 1 = 可走
static std::vector<Light> gLights;
static glm::ivec2         gStartCell(1, 1);
static glm::ivec2         gFigureCell(-1, -1);
static int                gSeed = 20261128;

static Camera*            gCamera = nullptr;
static float              gAspect = 16.0f / 9.0f;

// ---------------------------------------------------------------------------
//  地形高度：只与 x 相关，形成“平地 -> 下坡 -> 平地 -> 上坡 -> 平地”
// ---------------------------------------------------------------------------
static float heightAt(float x)
{
    const float X1 = 12.0f, X2 = 20.0f, X3 = 26.0f, X4 = 34.0f;
    const float S_DOWN = -0.045f, S_UP = 0.05f;
    const float Y0 = 0.05f;

    if (x <= X1) return Y0;
    if (x <= X2) return Y0 + S_DOWN * (x - X1);
    float y2 = Y0 + S_DOWN * (X2 - X1);
    if (x <= X3) return y2;
    if (x <= X4) return y2 + S_UP * (x - X3);
    return y2 + S_UP * (X4 - X3);
}

static inline char cellAt(int i, int j)
{
    if (i < 0 || j < 0 || i >= MW || j >= MH) return 0;
    return gCells[j * MW + i];
}

// ---------------------------------------------------------------------------
//  迷宫生成（随机深度优先 + 少量开洞形成回路/岔路）
// ---------------------------------------------------------------------------
static void generateMaze(int seed)
{
    gCells.assign(MW * MH, 0);
    std::mt19937 rng(seed);

    auto idx = [](int i, int j) { return j * MW + i; };

    gCells[idx(1, 1)] = 1;
    std::vector<glm::ivec2> stack;
    stack.push_back(glm::ivec2(1, 1));

    int dx[4] = { 0, 0, -1, 1 };
    int dz[4] = { -1, 1, 0, 0 };

    while (!stack.empty())
    {
        glm::ivec2 c = stack.back();
        std::vector<int> cand;
        for (int k = 0; k < 4; ++k)
        {
            int ni = c.x + dx[k] * 2;
            int nj = c.y + dz[k] * 2;
            if (ni <= 0 || nj <= 0 || ni >= MW - 1 || nj >= MH - 1) continue;
            if (gCells[idx(ni, nj)]) continue;
            cand.push_back(k);
        }
        if (cand.empty())
        {
            stack.pop_back();
            continue;
        }
        int k = cand[rng() % cand.size()];
        int ni = c.x + dx[k] * 2;
        int nj = c.y + dz[k] * 2;
        gCells[idx(c.x + dx[k], c.y + dz[k])] = 1;
        gCells[idx(ni, nj)] = 1;
        stack.push_back(glm::ivec2(ni, nj));
    }

    // 打通少量“暗门”，让走廊出现回路与 T 形岔口，更像后室而非纯迷宫
    for (int j = 1; j < MH - 1; ++j)
        for (int i = 1; i < MW - 1; ++i)
        {
            if (gCells[idx(i, j)]) continue;
            bool hOpen = cellAt(i - 1, j) && cellAt(i + 1, j);
            bool vOpen = cellAt(i, j - 1) && cellAt(i, j + 1);
            if ((hOpen || vOpen) && (rng() % 100) < 12)
                gCells[idx(i, j)] = 1;
        }

    // 出生点放在全图最长走廊的中段，保证一睁眼就是“看不到尽头的黄走廊”
    {
        int bestLen = 0, bx = 1, by = 1;
        for (int j = 1; j < MH - 1; ++j)
            for (int i = 1; i < MW - 1; ++i)
            {
                if (!cellAt(i, j)) continue;
                int len = 0;
                for (int k = i; k < MW && cellAt(k, j); ++k) ++len;
                if (len > bestLen) { bestLen = len; bx = i + len / 2; by = j; }
                len = 0;
                for (int k = j; k < MH && cellAt(i, k); ++k) ++len;
                if (len > bestLen) { bestLen = len; bx = i; by = j + len / 2; }
            }
        gStartCell = glm::ivec2(bx, by);
    }
}

// ---------------------------------------------------------------------------
//  布灯：按最小间距 5 米均匀撒灯，其中一部分是“坏灯/暗灯”
// ---------------------------------------------------------------------------
static void placeLights(int seed)
{
    gLights.clear();
    std::mt19937 rng(seed + 7777);

    std::vector<glm::ivec2> walk;
    for (int j = 0; j < MH; ++j)
        for (int i = 0; i < MW; ++i)
            if (gCells[j * MW + i]) walk.push_back(glm::ivec2(i, j));

    std::shuffle(walk.begin(), walk.end(), rng);

    for (size_t k = 0; k < walk.size() && gLights.size() < 14; ++k)
    {
        glm::ivec2 c = walk[k];
        float wx = (c.x + 0.5f) * CELL;
        float wz = (c.y + 0.5f) * CELL;
        bool tooClose = false;
        for (size_t m = 0; m < gLights.size(); ++m)
        {
            glm::vec2 a(wx, wz), b(gLights[m].pos.x, gLights[m].pos.z);
            if (glm::distance(a, b) < 5.0f) { tooClose = true; break; }
        }
        if (tooClose) continue;

        Light L;
        L.pos = glm::vec3(wx, heightAt(wx) + WALL_H - 0.06f, wz);
        L.color = glm::vec3(1.0f, 0.94f, 0.76f);      // 荧光灯的暖白偏黄
        L.range = 12.0f;
        L.base = 2.2f;
        L.phase = (float)(rng() % 1000) / 1000.0f * 6.28f;
        L.bad = (gLights.size() % 5 == 2);            // 每 5 盏坏 1 盏
        if (L.bad) { L.range = 6.0f; L.base = 0.55f; }
        gLights.push_back(L);
    }

    // 保证出生点附近有光（否则第一屏几乎全黑），但仍保留一处坏灯
    float sx = (gStartCell.x + 0.5f) * CELL;
    float sz = (gStartCell.y + 0.5f) * CELL;
    bool nearLamp = false;
    for (size_t k = 0; k < gLights.size(); ++k)
    {
        float dx = gLights[k].pos.x - sx;
        float dz = gLights[k].pos.z - sz;
        if (dx * dx + dz * dz < 16.0f) { nearLamp = true; break; }
    }
    if (!nearLamp)
    {
        Light L;
        L.pos = glm::vec3(sx, heightAt(sx) + WALL_H - 0.06f, sz);
        L.color = glm::vec3(1.0f, 0.94f, 0.76f);
        L.range = 12.0f;
        L.base = 2.2f;
        L.phase = 1.2f;
        L.bad = false;
        gLights.push_back(L);
    }
}

// ---------------------------------------------------------------------------
//  找一条最远的死胡同，放“远处的人影”（低恐元素）
// ---------------------------------------------------------------------------
static void pickFigureCell()
{
    int bestScore = -1;
    glm::ivec2 best(1, 1);

    for (int j = 1; j < MH - 1; ++j)
        for (int i = 1; i < MW - 1; ++i)
        {
            if (!cellAt(i, j)) continue;
            int n = 0;
            if (cellAt(i - 1, j)) ++n;
            if (cellAt(i + 1, j)) ++n;
            if (cellAt(i, j - 1)) ++n;
            if (cellAt(i, j + 1)) ++n;
            int score = (n == 1) ? 10000 : 0;                       // 死胡同优先
            if (n == 1)                                             // 且要求这条死胡同走廊够长，
            {                                                       // 否则相机离人影太近，看不到“远处的剪影”
                int dir = -1;
                if      (cellAt(i - 1, j)) dir = 0;
                else if (cellAt(i + 1, j)) dir = 1;
                else if (cellAt(i, j - 1)) dir = 2;
                else                       dir = 3;
                const int dxs[4] = { -1, 1, 0, 0 };
                const int dzs[4] = { 0, 0, -1, 1 };
                int run = 0, x = i + dxs[dir], z = j + dzs[dir];
                while (x > 0 && z > 0 && x < MW - 1 && z < MH - 1 && cellAt(x, z))
                {
                    ++run; x += dxs[dir]; z += dzs[dir];
                }
                score += std::min(run, 10) * 400;
            }
            score += std::abs(i - gStartCell.x) + std::abs(j - gStartCell.y);
            if (score > bestScore) { bestScore = score; best = glm::ivec2(i, j); }
        }

    gFigureCell = best;
}

// ---------------------------------------------------------------------------
//  程序化贴图
// ---------------------------------------------------------------------------
static inline float hash21(float x, float y)
{
    float h = std::sin(x * 127.1f + y * 311.7f) * 43758.5453f;
    return h - std::floor(h);
}

static float vnoise(float x, float y)
{
    float xi = std::floor(x), yi = std::floor(y);
    float xf = x - xi, yf = y - yi;
    float u = xf * xf * (3.0f - 2.0f * xf);
    float v = yf * yf * (3.0f - 2.0f * yf);
    float a = hash21(xi, yi);
    float b = hash21(xi + 1.0f, yi);
    float c = hash21(xi, yi + 1.0f);
    float d = hash21(xi + 1.0f, yi + 1.0f);
    return a * (1 - u) * (1 - v) + b * u * (1 - v) + c * (1 - u) * v + d * u * v;
}

static float fbm(float x, float y, int oct)
{
    float s = 0.0f, amp = 0.5f, f = 1.0f;
    for (int i = 0; i < oct; ++i)
    {
        s += amp * vnoise(x * f, y * f);
        f *= 2.0f;
        amp *= 0.5f;
    }
    return s;
}

static inline unsigned char clampB(float v)
{
    return (unsigned char)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

// 潮湿地毯（黄褐色、纤维纹、积水渍）
static std::vector<unsigned char> makeCarpet(int S)
{
    std::vector<unsigned char> d(S * S * 3);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            float fx = (float)x, fy = (float)y;
            float n = fbm(fx / 26.0f, fy / 26.0f, 4);
            float fiber = 0.030f * std::sin(fx * 2.7f + fy * 0.9f) +
                          0.020f * std::sin(fy * 5.3f);
            float stain = fbm(fx / 70.0f + 11.0f, fy / 70.0f + 3.0f, 3);
            float k = 1.0f + 0.22f * (n - 0.5f) + fiber;
            if (stain < 0.36f) k *= 0.78f;                  // 水渍暗斑
            if (hash21(fx, fy) > 0.90f) k *= 0.80f;         // 细碎颗粒

            float r = 0.470f * k, g = 0.400f * k, b = 0.250f * k;
            size_t o = ((size_t)y * S + x) * 3;
            d[o + 0] = clampB(r * 255.0f);
            d[o + 1] = clampB(g * 255.0f);
            d[o + 2] = clampB(b * 255.0f);
        }
    return d;
}

// 老旧黄墙纸：竖条纹 + 泛黄污渍 + 下部水痕
static std::vector<unsigned char> makeWallpaper(int S)
{
    std::vector<unsigned char> d(S * S * 3);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            float fx = (float)x, fy = (float)y;
            float stripe = ((x % 26) < 13) ? 0.020f : -0.016f;
            float n = fbm(fx / 18.0f, fy / 18.0f, 4) - 0.5f;
            float streak = 0.022f * std::sin(fy / 3.0f + fx * 0.05f);

            float k = 1.0f + stripe + 0.20f * n + streak;

            // 墙根处的潮气/污渍（越靠下越脏）
            float blot = fbm(fx / 60.0f + 7.0f, fy / 60.0f, 3) - 0.5f;   // 无方向性污渍，避免出现横向条纹
            k += 0.10f * blot;
            if (hash21(fx * 1.7f, fy) > 0.94f) k *= 0.86f;

            float r = 0.700f * k, g = 0.645f * k, b = 0.395f * k;
            size_t o = ((size_t)y * S + x) * 3;
            d[o + 0] = clampB(r * 255.0f);
            d[o + 1] = clampB(g * 255.0f);
            d[o + 2] = clampB(b * 255.0f);
        }
    return d;
}

// 天花板：矿棉板 + 板缝 + 泛黄
static std::vector<unsigned char> makeCeiling(int S)
{
    std::vector<unsigned char> d(S * S * 3);
    for (int y = 0; y < S; ++y)
        for (int x = 0; x < S; ++x)
        {
            float fx = (float)x, fy = (float)y;
            float n = fbm(fx / 12.0f, fy / 12.0f, 3) - 0.5f;
            float k = 1.08f + 0.16f * n;
            if ((x % 64) < 2 || (y % 64) < 2) k *= 0.72f;      // 板缝
            float stain = fbm(fx / 60.0f + 21.0f, fy / 60.0f + 5.0f, 3);
            if (stain < 0.34f) k *= 0.86f;
            float r = 0.660f * k, g = 0.645f * k, b = 0.560f * k;
            size_t o = ((size_t)y * S + x) * 3;
            d[o + 0] = clampB(r * 255.0f);
            d[o + 1] = clampB(g * 255.0f);
            d[o + 2] = clampB(b * 255.0f);
        }
    return d;
}

// 荧光灯面板：中间亮、边缘轻微收光，做出灯管感
static std::vector<unsigned char> makeLamp(int W, int H)
{
    std::vector<unsigned char> d(W * H * 3);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
        {
            float u = (float)x / (W - 1), v = (float)y / (H - 1);
            float cu = std::abs(u * 2.0f - 1.0f), cv = std::abs(v * 2.0f - 1.0f);
            float glow = std::pow(std::max(0.0f, 1.0f - std::pow(cv, 2.2f)), 0.55f);
            glow *= (1.0f - 0.35f * std::pow(cu, 4.0f));
            float core = std::pow(std::max(0.0f, 1.0f - cu), 6.0f) * 0.25f;
            float k = glow + core;
            float r = (1.00f * k + 0.10f), g = (0.97f * k + 0.09f), b = (0.82f * k + 0.08f);
            size_t o = ((size_t)y * W + x) * 3;
            d[o + 0] = clampB(r * 255.0f);
            d[o + 1] = clampB(g * 255.0f);
            d[o + 2] = clampB(b * 255.0f);
        }
    return d;
}

// 远处人影：模糊的深色剪影（RGBA）
static std::vector<unsigned char> makeFigure(int W, int H)
{
    std::vector<unsigned char> d(W * H * 4, 0);
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
        {
            float cx = W * 0.5f;
            float fx = (float)x, fy = (float)y;

            // 头：椭圆
            float hx = (fx - cx) / (W * 0.19f);
            float hy = (fy - H * 0.22f) / (H * 0.13f);
            float head = hx * hx + hy * hy;

            // 身体：上窄下宽的梯形
            float t = (fy - H * 0.34f) / (H * 0.66f);
            float halfW = (W * 0.13f) + (W * 0.17f) * glm::clamp(t, 0.0f, 1.0f);
            float body = std::abs(fx - cx) / halfW;
            if (t < 0.0f || t > 1.0f) body = 99.0f;

            float inside = std::min(head, body);
            float alpha = 0.0f;
            if (inside < 1.0f) alpha = 1.0f;
            else if (inside < 1.25f) alpha = (1.25f - inside) / 0.25f;
            alpha *= 0.62f;

            // 边缘再糊一点，避免看起来像贴纸
            alpha *= 0.70f + 0.30f * fbm(fx / 9.0f, fy / 9.0f, 2);

            size_t o = ((size_t)y * W + x) * 4;
            d[o + 0] = clampB(14.0f);
            d[o + 1] = clampB(13.0f);
            d[o + 2] = clampB(12.0f);
            d[o + 3] = clampB(alpha * 255.0f);
        }
    return d;
}

static unsigned int makeTexture(const std::vector<unsigned char>& data, int w, int h, bool alpha)
{
    unsigned int id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, alpha ? GL_RGBA : GL_RGB, w, h, 0,
                 alpha ? GL_RGBA : GL_RGB, GL_UNSIGNED_BYTE, data.data());
    glGenerateMipmap(GL_TEXTURE_2D);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    return id;
}

// ---------------------------------------------------------------------------
//  网格构建
// ---------------------------------------------------------------------------
static void addQuad(std::vector<Vertex>& v,
                    glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d,
                    glm::vec3 n,
                    glm::vec2 ua, glm::vec2 ub, glm::vec2 uc, glm::vec2 ud)
{
    v.push_back({ a, n, ua });
    v.push_back({ b, n, ub });
    v.push_back({ c, n, uc });

    v.push_back({ a, n, ua });
    v.push_back({ c, n, uc });
    v.push_back({ d, n, ud });
}

static void buildScene(std::vector<Vertex>& floors, std::vector<Vertex>& walls,
                       std::vector<Vertex>& ceils, std::vector<Vertex>& lamps,
                       std::vector<Vertex>& figure)
{
    // 地面 / 天花板 / 墙面
    for (int j = 0; j < MH; ++j)
        for (int i = 0; i < MW; ++i)
        {
            if (!cellAt(i, j)) continue;

            float x0 = i * CELL, x1 = x0 + CELL;
            float z0 = j * CELL, z1 = z0 + CELL;
            float h0 = heightAt(x0), h1 = heightAt(x1);

            // 地面（法线朝上）
            addQuad(floors,
                { x0, h0, z0 }, { x1, h1, z0 }, { x1, h1, z1 }, { x0, h0, z1 },
                { 0.0f, 1.0f, 0.0f },
                { x0 * 1.10f, z0 * 1.10f }, { x1 * 1.10f, z0 * 1.10f },
                { x1 * 1.10f, z1 * 1.10f }, { x0 * 1.10f, z1 * 1.10f });

            // 天花板（法线朝下）
            addQuad(ceils,
                { x0, h0 + WALL_H, z0 }, { x1, h1 + WALL_H, z0 },
                { x1, h1 + WALL_H, z1 }, { x0, h0 + WALL_H, z1 },
                { 0.0f, -1.0f, 0.0f },
                { x0 * 1.00f, z0 * 1.00f }, { x1 * 1.00f, z0 * 1.00f },
                { x1 * 1.00f, z1 * 1.00f }, { x0 * 1.00f, z1 * 1.00f });

            // 四面墙：只在“可走格 ↔ 实心格/边界”的边上生成，朝可走侧的法线
            if (!cellAt(i, j - 1))
                addQuad(walls,
                    { x0, h0, z0 }, { x1, h1, z0 },
                    { x1, h1 + WALL_H, z0 }, { x0, h0 + WALL_H, z0 },
                    { 0.0f, 0.0f, -1.0f },
                    { x0 * 1.70f, h0 * 1.06f }, { x1 * 1.70f, h1 * 1.06f },
                    { x1 * 1.70f, (h1 + WALL_H) * 1.06f }, { x0 * 1.70f, (h0 + WALL_H) * 1.06f });

            if (!cellAt(i, j + 1))
                addQuad(walls,
                    { x1, h1, z1 }, { x0, h0, z1 },
                    { x0, h0 + WALL_H, z1 }, { x1, h1 + WALL_H, z1 },
                    { 0.0f, 0.0f, 1.0f },
                    { x1 * 1.70f, h1 * 1.06f }, { x0 * 1.70f, h0 * 1.06f },
                    { x0 * 1.70f, (h0 + WALL_H) * 1.06f }, { x1 * 1.70f, (h1 + WALL_H) * 1.06f });

            if (!cellAt(i - 1, j))
                addQuad(walls,
                    { x0, h0, z1 }, { x0, h0, z0 },
                    { x0, h0 + WALL_H, z0 }, { x0, h0 + WALL_H, z1 },
                    { -1.0f, 0.0f, 0.0f },
                    { z1 * 1.70f, h0 * 1.06f }, { z0 * 1.70f, h0 * 1.06f },
                    { z0 * 1.70f, (h0 + WALL_H) * 1.06f }, { z1 * 1.70f, (h0 + WALL_H) * 1.06f });

            if (!cellAt(i + 1, j))
                addQuad(walls,
                    { x1, h1, z0 }, { x1, h1, z1 },
                    { x1, h1 + WALL_H, z1 }, { x1, h1 + WALL_H, z0 },
                    { 1.0f, 0.0f, 0.0f },
                    { z0 * 1.70f, h1 * 1.06f }, { z1 * 1.70f, h1 * 1.06f },
                    { z1 * 1.70f, (h1 + WALL_H) * 1.06f }, { z0 * 1.70f, (h1 + WALL_H) * 1.06f });
        }

    // 灯面板（略低于天花板）
    for (size_t k = 0; k < gLights.size(); ++k)
    {
        glm::vec3 c = gLights[k].pos;
        float y = heightAt(c.x) + WALL_H - 0.03f;
        float hw = 0.62f, hd = 0.20f;
        addQuad(lamps,
            { c.x - hw, y, c.z - hd }, { c.x + hw, y, c.z - hd },
            { c.x + hw, y, c.z + hd }, { c.x - hw, y, c.z + hd },
            { 0.0f, -1.0f, 0.0f },
            { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 1.0f, 1.0f }, { 0.0f, 1.0f });
    }

    // 人影（billboard，本地坐标：底部中心在原点）
    if (gFigureCell.x >= 0)
    {
        addQuad(figure,
            { -0.62f, 0.0f, 0.0f }, { 0.62f, 0.0f, 0.0f },
            { 0.74f, 2.05f, 0.0f }, { -0.74f, 2.05f, 0.0f },
            { 0.0f, 0.0f, 1.0f },
            { 0.0f, 1.0f }, { 1.0f, 1.0f }, { 1.0f, 0.0f }, { 0.0f, 0.0f });
    }
}

static unsigned int uploadMesh(const std::vector<Vertex>& verts, unsigned int& vao, unsigned int& vbo)
{
    glGenVertexArrays(1, &vao);
    glGenBuffers(1, &vbo);
    glBindVertexArray(vao);
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glBufferData(GL_ARRAY_BUFFER, verts.size() * sizeof(Vertex), verts.data(), GL_STATIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(sizeof(glm::vec3)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(Vertex), (void*)(sizeof(glm::vec3) * 2));
    glBindVertexArray(0);

    return (unsigned int)verts.size();
}

// ---------------------------------------------------------------------------
//  碰撞：圆 vs 实心格
// ---------------------------------------------------------------------------
static void resolveCollision(glm::vec3& p)
{
    for (int dj = -1; dj <= 1; ++dj)
        for (int di = -1; di <= 1; ++di)
        {
            int i = (int)std::floor(p.x / CELL) + di;
            int j = (int)std::floor(p.z / CELL) + dj;
            if (i < 0 || j < 0 || i >= MW || j >= MH) continue;
            if (cellAt(i, j)) continue;

            float x0 = i * CELL, x1 = x0 + CELL;
            float z0 = j * CELL, z1 = z0 + CELL;

            float cx = std::min(std::max(p.x, x0), x1);
            float cz = std::min(std::max(p.z, z0), z1);

            float dx = p.x - cx, dz = p.z - cz;
            float d2 = dx * dx + dz * dz;

            if (d2 < PLAYER_R * PLAYER_R)
            {
                if (d2 > 1e-8f)
                {
                    float d = std::sqrt(d2);
                    p.x = cx + dx / d * PLAYER_R;
                    p.z = cz + dz / d * PLAYER_R;
                }
                else
                {
                    // 圆心正好落在格内：沿最短方向推出
                    float l = p.x - x0, r = x1 - p.x, u = p.z - z0, dd = z1 - p.z;
                    float m = std::min(std::min(l, r), std::min(u, dd));
                    if (m == l)      p.x = x0 - PLAYER_R;
                    else if (m == r) p.x = x1 + PLAYER_R;
                    else if (m == u) p.z = z0 - PLAYER_R;
                    else             p.z = z1 + PLAYER_R;
                }
            }
        }

    // 世界边界
    p.x = std::min(std::max(p.x, PLAYER_R), MW * CELL - PLAYER_R);
    p.z = std::min(std::max(p.z, PLAYER_R), MH * CELL - PLAYER_R);
}

// ---------------------------------------------------------------------------
//  输入
// ---------------------------------------------------------------------------
static bool  gFirstMouse = true;
static float gLastX = 0.0f, gLastY = 0.0f;
static bool  gMouseLook = true;

static void mouse_callback(GLFWwindow* window, double xpos, double ypos)
{
    if (!gMouseLook || !gCamera) return;
    if (gFirstMouse) { gLastX = (float)xpos; gLastY = (float)ypos; gFirstMouse = false; }
    float dx = (float)xpos - gLastX;
    float dy = gLastY - (float)ypos;
    gLastX = (float)xpos;
    gLastY = (float)ypos;
    gCamera->ProcessMouseMovement(dx, dy);
}

static void scroll_callback(GLFWwindow* window, double xoffset, double yoffset)
{
    if (gCamera) gCamera->ProcessMouseScroll((float)yoffset);
}

static void framebuffer_size_callback(GLFWwindow* window, int width, int height)
{
    if (height <= 0) return;
    glViewport(0, 0, width, height);
    gAspect = (float)width / (float)height;
}

// ---------------------------------------------------------------------------
//  命令行参数
// ---------------------------------------------------------------------------
struct Options
{
    int   seed = 20261128;
    bool  printMap = false;
    bool  listShots = false;
    int   tour = -1;
    float px = -1.0f, pz = -1.0f, yaw = -90.0f, pitch = 0.0f;
    bool  haveView = false;
    float timeout = 0.0f;
    int   width = 1280, height = 720;
};

static Options parseArgs(int argc, char** argv)
{
    Options o;
    for (int i = 1; i < argc; ++i)
    {
        std::string a = argv[i];
        if (a == "--seed" && i + 1 < argc) o.seed = std::atoi(argv[++i]);
        else if (a == "--printmap") o.printMap = true;
        else if (a == "--shots") o.listShots = true;
        else if (a == "--tour" && i + 1 < argc) o.tour = std::atoi(argv[++i]);
        else if (a == "--view" && i + 4 < argc)
        {
            o.px = (float)std::atof(argv[++i]);
            o.pz = (float)std::atof(argv[++i]);
            o.yaw = (float)std::atof(argv[++i]);
            o.pitch = (float)std::atof(argv[++i]);
            o.haveView = true;
        }
        else if (a == "--timeout" && i + 1 < argc) o.timeout = (float)std::atof(argv[++i]);
        else if (a == "--size" && i + 2 < argc)
        {
            o.width = std::atoi(argv[++i]);
            o.height = std::atoi(argv[++i]);
        }
    }
    return o;
}

static void printMap(){
    std::cout << "seed = " << gSeed << "\n";
    std::cout << "grid " << MW << " x " << MH << "  cell=" << CELL << "m\n\n";
    for (int j = 0; j < MH; ++j)
    {
        for (int i = 0; i < MW; ++i)
        {
            char c = cellAt(i, j) ? '.' : '#';
            if (i == gStartCell.x && j == gStartCell.y) c = 'S';
            if (i == gFigureCell.x && j == gFigureCell.y) c = 'F';
            for (size_t k = 0; k < gLights.size(); ++k)
            {
                int li = (int)(gLights[k].pos.x / CELL);
                int lj = (int)(gLights[k].pos.z / CELL);
                if (li == i && lj == j) c = gLights[k].bad ? 'b' : 'L';
            }
            std::cout << c;
        }
        std::cout << "\n";
    }
    std::cout << "\n起点 (m): (" << (gStartCell.x + 0.5f) * CELL << ", " << (gStartCell.y + 0.5f) * CELL << ")\n";
    std::cout << "人影格 (" << gFigureCell.x << "," << gFigureCell.y << ") 世界 (m): ("
              << (gFigureCell.x + 0.5f) * CELL << ", " << (gFigureCell.y + 0.5f) * CELL << ")\n";
    for (size_t k = 0; k < gLights.size(); ++k)
    {
        const Light& L = gLights[k];
        std::cout << "灯" << k << (L.bad ? "[坏]" : "    ") << " (" << L.pos.x << ", " << L.pos.y << ", " << L.pos.z << ")";
        if (k % 2 == 1) std::cout << "\n";
    }
    std::cout << "\n";
}

// ---------------------------------------------------------------------------
//  自动选景：给报告截图挑“不同区域/不同光照”的机位
// ---------------------------------------------------------------------------
struct Shot
{
    std::string name;
    glm::vec3   pos;
    float       yaw;
    float       pitch;
};

static float yawFromVec(float dx, float dz)
{
    return (float)(std::atan2(dz, dx) * 180.0 / 3.14159265);
}

static int straightRun(int i, int j, int di, int dj)
{
    int n = 0;
    while (cellAt(i + di * (n + 1), j + dj * (n + 1))) ++n;
    return n;
}

// 出生点朝哪个方向看：选四个方向中“直行可走格数”最多的那个
static float bestStartYaw(int cx, int cy)
{
    const int   dx[4]  = { 1, 0, -1, 0 };
    const int   dz[4]  = { 0, 1, 0, -1 };
    const float yaw[4] = { 0.0f, 90.0f, 180.0f, 270.0f };
    int best = -1; float bestYaw = 0.0f;
    for (int k = 0; k < 4; ++k)
    {
        int n = 0, x = cx + dx[k], z = cy + dz[k];
        while (x >= 0 && z >= 0 && x < MW && z < MH && cellAt(x, z))
        {
            ++n; x += dx[k]; z += dz[k];
        }
        if (n > best) { best = n; bestYaw = yaw[k]; }
    }
    return bestYaw;
}

static std::vector<Shot> buildShots()
{
    std::vector<Shot> shots;

    auto push = [&](const std::string& name, float cx, float cz, float yaw, float pitch) {
        Shot s;
        s.name = name;
        s.pos = glm::vec3(cx, heightAt(cx) + EYE_H, cz);
        s.yaw = yaw;
        s.pitch = pitch;
        shots.push_back(s);
    };

    auto center = [](int i, int j, float* x, float* z) {
        *x = (i + 0.5f) * CELL;
        *z = (j + 0.5f) * CELL;
    };

    // ① 起点
    float sx, sz;
    center(gStartCell.x, gStartCell.y, &sx, &sz);
    float yaw0 = bestStartYaw(gStartCell.x, gStartCell.y);
    push("起点走廊", sx, sz, yaw0, -1.0f);

    // ② 最长直廊（横向 / 纵向取更长者）
    int bestLen = 0, bi = 0, bj = 0, dir = 0;
    for (int j = 1; j < MH - 1; ++j)
    {
        int run = 0;
        for (int i = 1; i < MW - 1; ++i)
        {
            if (cellAt(i, j)) { ++run; if (run > bestLen) { bestLen = run; bi = i - run + 1; bj = j; dir = 0; } }
            else run = 0;
        }
    }
    for (int i = 1; i < MW - 1; ++i)
    {
        int run = 0;
        for (int j = 1; j < MH - 1; ++j)
        {
            if (cellAt(i, j)) { ++run; if (run > bestLen) { bestLen = run; bi = i; bj = j - run + 1; dir = 1; } }
            else run = 0;
        }
    }
    if (bestLen >= 3)
    {
        float x, z;
        center(bi, bj, &x, &z);
        push("最长直廊", x, z, dir == 0 ? 0.0f : 90.0f, -1.0f);
    }

    // ③ 下坡段（x 在 13~17 之间，能沿 +x 看到远处）
    for (int j = 1; j < MH - 1; ++j)
        for (int i = 1; i < MW - 1; ++i)
        {
            float x, z;
            center(i, j, &x, &z);
            if (x > 13.0f && x < 17.0f && cellAt(i, j) && straightRun(i, j, 1, 0) >= 3)
            {
                push("下坡走廊", x, z, 0.0f, -3.0f);
                j = MH; break;
            }
        }

    // ④ 上坡段（x 在 27~31）
    for (int j = 1; j < MH - 1; ++j)
        for (int i = 1; i < MW - 1; ++i)
        {
            float x, z;
            center(i, j, &x, &z);
            if (x > 27.0f && x < 31.0f && cellAt(i, j) && straightRun(i, j, 1, 0) >= 3)
            {
                push("上坡走廊", x, z, 0.0f, -1.0f);
                j = MH; break;
            }
        }

    // ⑤ 三岔口
    int jx = -1, jy = -1, jdir = 0;
    for (int j = 1; j < MH - 1 && jx < 0; ++j)
    {
        for (int i = 1; i < MW - 1; ++i)
        {
            int n = 0;
            int ddx[4] = { 1, -1, 0, 0 };
            int ddz[4] = { 0, 0, 1, -1 };
            for (int k = 0; k < 4; ++k)
                if (cellAt(i + ddx[k], j + ddz[k])) ++n;
            if (n >= 3)
            {
                int bestDepth = -1;
                for (int k = 0; k < 4; ++k)
                {
                    int d = straightRun(i, j, ddx[k], ddz[k]);
                    if (d > bestDepth) { bestDepth = d; jdir = k; }
                }
                jx = i; jy = j;
                break;
            }
        }
    }
    if (jx >= 0)
    {
        float x, z;
        center(jx, jy, &x, &z);
        float dx = (jdir == 0) ? 1.0f : (jdir == 1 ? -1.0f : 0.0f);
        float dz = (jdir == 2) ? 1.0f : (jdir == 3 ? -1.0f : 0.0f);
        push("三岔路口", x, z, yawFromVec(dx, dz), -1.0f);
    }

    // ⑥ 最暗区域（离所有灯最远的可走格）
    int di_ = -1, dj_ = -1, ddir = 0;
    float maxMinDist = -1.0f;
    for (int j = 1; j < MH - 1; ++j)
        for (int i = 1; i < MW - 1; ++i)
        {
            if (!cellAt(i, j)) continue;
            float x, z;
            center(i, j, &x, &z);
            float mind = 1e9f;
            for (size_t k = 0; k < gLights.size(); ++k)
            {
                float ddx = gLights[k].pos.x - x;
                float ddz = gLights[k].pos.z - z;
                float d = std::sqrt(ddx * ddx + ddz * ddz);
                if (d < mind) mind = d;
            }
            int depth = 0;
            for (int k = 0; k < 4; ++k)
            {
                int ddx[4] = { 1, -1, 0, 0 };
                int ddz[4] = { 0, 0, 1, -1 };
                int d = straightRun(i, j, ddx[k], ddz[k]);
                if (d > depth) { depth = d; ddir = k; }
            }
            if (depth >= 2 && mind > maxMinDist) { maxMinDist = mind; di_ = i; dj_ = j; }
        }
    if (di_ >= 0)
    {
        float x, z;
        center(di_, dj_, &x, &z);
        float dx = (ddir == 0) ? 1.0f : (ddir == 1 ? -1.0f : 0.0f);
        float dz = (ddir == 2) ? 1.0f : (ddir == 3 ? -1.0f : 0.0f);
        push("远离灯光的暗区", x, z, yawFromVec(dx, dz), -2.0f);
    }

    // ⑦ 人影所在的死胡同：站在走廊里回望剪影
    if (gFigureCell.x >= 0)
    {
        int nb = -1;
        int ddx[4] = { 1, -1, 0, 0 };
        int ddz[4] = { 0, 0, 1, -1 };
        for (int k = 0; k < 4; ++k)
            if (cellAt(gFigureCell.x + ddx[k], gFigureCell.y + ddz[k])) { nb = k; break; }

        if (nb >= 0)
        {
            int ci = gFigureCell.x, cj = gFigureCell.y;
            for (int step = 0; step < 4; ++step)
            {
                if (!cellAt(ci + ddx[nb], cj + ddz[nb])) break;
                ci += ddx[nb];
                cj += ddz[nb];
            }
            float x, z;
            center(ci, cj, &x, &z);
            float fx = (gFigureCell.x + 0.5f) * CELL;
            float fz = (gFigureCell.y + 0.5f) * CELL;
            push("死胡同尽头的剪影", x, z, yawFromVec(fx - x, fz - z), 0.0f);
        }
    }

    return shots;
}

// ---------------------------------------------------------------------------
//  main
// ---------------------------------------------------------------------------
int main(int argc, char** argv)
{
    Options opt = parseArgs(argc, argv);
    gSeed = opt.seed;
    gFigureCell = gStartCell;

    generateMaze(gSeed);
    placeLights(gSeed);
    pickFigureCell();

    if (opt.tour >= 0 || opt.listShots)
    {
        std::vector<Shot> shots = buildShots();
        if (opt.listShots)
        {
            for (size_t k = 0; k < shots.size(); ++k)
                std::printf("%d\t%s\t(%.2f, %.2f, %.2f)\t yaw=%.1f  pitch=%.1f\n",
                            (int)k, shots[k].name.c_str(),
                            shots[k].pos.x, shots[k].pos.y, shots[k].pos.z,
                            shots[k].yaw, shots[k].pitch);
            return 0;
        }
        if (opt.tour < (int)shots.size())
        {
            const Shot& s = shots[opt.tour];
            opt.px = s.pos.x;
            opt.pz = s.pos.z;
            opt.yaw = s.yaw;
            opt.pitch = s.pitch;
            opt.haveView = true;
            std::printf("[tour %d] %s  pos=(%.2f, %.2f, %.2f) yaw=%.1f pitch=%.1f\n",
                        opt.tour, s.name.c_str(), s.pos.x, s.pos.y, s.pos.z, s.yaw, s.pitch);
        }
    }

    if (opt.printMap)
    {
        printMap();
        return 0;
    }

    // ---------------- GLFW ----------------
    glfwInit();
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_SAMPLES, 4);

    GLFWwindow* window = glfwCreateWindow(opt.width, opt.height, "Backrooms", NULL, NULL);
    if (!window)
    {
        std::cout << "Failed to create GLFW window\n";
        glfwTerminate();
        return -1;
    }
    glfwMakeContextCurrent(window);
    glfwSetFramebufferSizeCallback(window, framebuffer_size_callback);

    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    {
        std::cout << "Failed to initialize GLAD\n";
        return -1;
    }

    glfwSwapInterval(1);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_MULTISAMPLE);

    int fbw, fbh;
    glfwGetFramebufferSize(window, &fbw, &fbh);
    glViewport(0, 0, fbw, fbh);
    gAspect = (float)fbw / (float)fbh;

    // ---------------- 着色器（从磁盘读取） ----------------
    auto findShader = [&](const std::string& name) -> std::string {
        std::string exePath = argv[0];
        fs::path exeDir = fs::absolute(exePath).parent_path();
        std::vector<fs::path> cands = {
            exeDir / "shaders" / name,
            exeDir / ".." / "shaders" / name,
            exeDir / ".." / ".." / "shaders" / name,
            fs::current_path() / "shaders" / name,
            fs::current_path() / ".." / "shaders" / name,
            fs::current_path() / ".." / ".." / "shaders" / name
        };
        for (const fs::path& p : cands)
            if (fs::exists(p)) return p.string();
        return name;
    };

    Shader sceneShader(findShader("scene.vert").c_str(), findShader("scene.frag").c_str());
    Shader uiShader(findShader("ui.vert").c_str(), findShader("ui.frag").c_str());

    // ---------------- 贴图 ----------------
    unsigned int texCarpet  = makeTexture(makeCarpet(512), 512, 512, false);
    unsigned int texWall    = makeTexture(makeWallpaper(512), 512, 512, false);
    unsigned int texCeil    = makeTexture(makeCeiling(512), 512, 512, false);
    unsigned int texLamp    = makeTexture(makeLamp(128, 64), 128, 64, false);
    unsigned int texFigure  = makeTexture(makeFigure(128, 256), 128, 256, true);

    // ---------------- 网格 ----------------
    std::vector<Vertex> floors, walls, ceils, lampsV, figureV;
    buildScene(floors, walls, ceils, lampsV, figureV);

    unsigned int vaoF, vboF, vaoW, vboW, vaosC, vboC, vaoL, vboL, vaoFig, vboFig;
    unsigned int nFloor = uploadMesh(floors, vaoF, vboF);
    unsigned int nWall  = uploadMesh(walls, vaoW, vboW);
    unsigned int nCeil  = uploadMesh(ceils, vaosC, vboC);
    unsigned int nLamp  = uploadMesh(lampsV, vaoL, vboL);
    unsigned int nFig   = uploadMesh(figureV, vaoFig, vboFig);

    // ---------------- 小地图 ----------------
    std::vector<unsigned char> mapPix(MW * MH * 4, 0);
    unsigned int texMap = 0;
    glGenTextures(1, &texMap);
    glBindTexture(GL_TEXTURE_2D, texMap);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, MW, MH, 0, GL_RGBA, GL_UNSIGNED_BYTE, mapPix.data());
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // UI 用的单位方块
    float uiQuad[] = {
        0.0f,0.0f, 0.0f,0.0f,
        1.0f,0.0f, 1.0f,0.0f,
        1.0f,1.0f, 1.0f,1.0f,
        1.0f,1.0f, 1.0f,1.0f,
        0.0f,1.0f, 0.0f,1.0f,
        0.0f,0.0f, 0.0f,0.0f
    };
    unsigned int vaoUI, vboUI;
    glGenVertexArrays(1, &vaoUI);
    glGenBuffers(1, &vboUI);
    glBindVertexArray(vaoUI);
    glBindBuffer(GL_ARRAY_BUFFER, vboUI);
    glBufferData(GL_ARRAY_BUFFER, sizeof(uiQuad), uiQuad, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void*)(2 * sizeof(float)));
    glBindVertexArray(0);

    // ---------------- 相机 ----------------
    glm::vec3 spawn((gStartCell.x + 0.5f) * CELL, 0.0f, (gStartCell.y + 0.5f) * CELL);
    spawn.y = heightAt(spawn.x) + EYE_H;

    float spawnYaw = bestStartYaw(gStartCell.x, gStartCell.y);

    Camera camera(spawn, glm::vec3(0.0f, 1.0f, 0.0f), spawnYaw, 0.0f);
    camera.MovementSpeed = 3.1f;
    gCamera = &camera;

    if (opt.haveView)
    {
        camera.Position = glm::vec3(opt.px, heightAt(opt.px) + EYE_H, opt.pz);
        camera.Yaw = opt.yaw;
        camera.Pitch = opt.pitch;
        camera.Front = glm::normalize(glm::vec3(
            std::cos(glm::radians(opt.yaw)) * std::cos(glm::radians(opt.pitch)),
            std::sin(glm::radians(opt.pitch)),
            std::sin(glm::radians(opt.yaw)) * std::cos(glm::radians(opt.pitch))));
        gMouseLook = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
    else
    {
        glfwSetCursorPosCallback(window, mouse_callback);
        glfwSetScrollCallback(window, scroll_callback);
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    }

    std::printf("seed=%d lights=%d figure=(%.1f,%.1f)\n",
                gSeed, (int)gLights.size(), (gFigureCell.x + 0.5f) * CELL, (gFigureCell.y + 0.5f) * CELL);

    // ---------------- 主循环 ----------------
    float lastTime = (float)glfwGetTime();
    float titleTimer = 0.0f;
    float fpsAccum = 0.0f;
    int   fpsFrames = 0;
    float fpsValue = 0.0f;
    float bobPhase = 0.0f;

    while (!glfwWindowShouldClose(window))
    {
        float now = (float)glfwGetTime();
        float dt = now - lastTime;
        lastTime = now;
        if (dt > 0.1f) dt = 0.1f;

        // ---- 输入与移动 ----
        if (!opt.haveView)
        {
            glm::vec3 fwd(camera.Front.x, 0.0f, camera.Front.z);
            if (glm::length(fwd) < 1e-4f) fwd = glm::vec3(0, 0, -1);
            fwd = glm::normalize(fwd);
            glm::vec3 right = glm::normalize(glm::cross(fwd, glm::vec3(0, 1, 0)));

            glm::vec3 vel(0.0f);
            if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) vel += fwd;
            if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) vel -= fwd;
            if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) vel -= right;
            if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) vel += right;

            float speed = camera.MovementSpeed;
            if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) speed *= 1.7f;

            if (glm::length(vel) > 0.001f)
            {
                vel = glm::normalize(vel);
                glm::vec3 p = camera.Position;
                p.x += vel.x * speed * dt;
                p.z += vel.z * speed * dt;
                resolveCollision(p);
                camera.Position.x = p.x;
                camera.Position.z = p.z;
                bobPhase += dt * 7.0f;
            }
            else
            {
                bobPhase *= 0.92f;
            }

            camera.Position.y = heightAt(camera.Position.x) + EYE_H + 0.018f * std::sin(bobPhase);

            if (glfwGetKey(window, GLFW_KEY_ESCAPE) == GLFW_PRESS)
                glfwSetWindowShouldClose(window, true);
        }

        // ---- 光源（按距离挑选最近的 12 盏）----
        glm::vec3 lp[MAX_LIGHTS], lc[MAX_LIGHTS];
        float lr[MAX_LIGHTS];
        int nLights = 0;

        std::vector<int> order(gLights.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = (int)i;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            float da = glm::dot(gLights[a].pos - camera.Position, gLights[a].pos - camera.Position);
            float db = glm::dot(gLights[b].pos - camera.Position, gLights[b].pos - camera.Position);
            return da < db;
        });

        for (size_t k = 0; k < order.size() && nLights < MAX_LIGHTS; ++k)
        {
            const Light& L = gLights[order[k]];
            float fl = 0.90f + 0.10f * std::sin(now * 1.7f + L.phase) +
                       0.03f * std::sin(now * 6.3f + L.phase * 2.0f);

            if (L.bad)
            {
                // 坏灯：整体很暗，偶尔“接不上电”，但绝不做高频强闪
                float drop = (std::sin(now * 0.8f + L.phase) > 0.75f) ? 0.35f : 1.0f;
                fl *= 0.35f * drop;
            }

            float intensity = L.base * fl;
            lp[nLights] = L.pos;
            lc[nLights] = L.color * intensity;
            lr[nLights] = L.range;
            ++nLights;
        }

        // ---- 绘制场景 ----
        glClearColor(FOG_COLOR.r, FOG_COLOR.g, FOG_COLOR.b, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

        glm::mat4 view = camera.GetViewMatrix();
        glm::mat4 proj = glm::perspective(glm::radians(camera.Zoom), gAspect, 0.1f, 100.0f);

        sceneShader.use();
        sceneShader.setMat4("uView", view);
        sceneShader.setMat4("uProj", proj);
        sceneShader.setMat4("uModel", glm::mat4(1.0f));
        sceneShader.setInt("uLightCount", nLights);
        glUniform3fv(glGetUniformLocation(sceneShader.ID, "uLightPos"), nLights, glm::value_ptr(lp[0]));
        glUniform3fv(glGetUniformLocation(sceneShader.ID, "uLightColor"), nLights, glm::value_ptr(lc[0]));
        glUniform1fv(glGetUniformLocation(sceneShader.ID, "uLightRange"), nLights, lr);
        sceneShader.setVec3("uCamPos", camera.Position);
        sceneShader.setVec3("uFogColor", FOG_COLOR);
        sceneShader.setFloat("uFogDensity", FOG_DENSITY);
        sceneShader.setVec2("uResolution", (float)fbw, (float)fbh);
        sceneShader.setFloat("uTime", now);
        sceneShader.setFloat("uVignette", 0.35f);
        sceneShader.setFloat("uGrain", 0.018f);
        sceneShader.setInt("uTex", 0);
        sceneShader.setFloat("uAlpha", 1.0f);

        auto drawMesh = [&](unsigned int vao, unsigned int count, unsigned int tex,
                            glm::vec3 tint, float emissive) {
            sceneShader.setVec3("uTint", tint);
            sceneShader.setFloat("uEmissive", emissive);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, tex);
            glBindVertexArray(vao);
            glDrawArrays(GL_TRIANGLES, 0, count);
        };

        drawMesh(vaoF, nFloor, texCarpet, glm::vec3(1.0f), 0.0f);            // 地面（受光）
        drawMesh(vaoW, nWall,  texWall,   glm::vec3(1.0f), 0.0f);            // 墙面
        drawMesh(vaosC, nCeil, texCeil,   glm::vec3(1.0f), 0.0f);            // 天花板
        drawMesh(vaoL, nLamp,  texLamp,   glm::vec3(1.0f), 1.0f);            // 灯板（自发光）

        // 远处人影（半透明 billboard，不发光、受雾影响，非常暗）
        if (nFig > 0 && gFigureCell.x >= 0)
        {
            glm::mat4 model(1.0f);
            glm::vec3 right = glm::normalize(glm::cross(camera.Front, glm::vec3(0, 1, 0)));
            model[0] = glm::vec4(right, 0.0f);
            model[1] = glm::vec4(0.0f, 1.0f, 0.0f, 0.0f);
            model[2] = glm::vec4(glm::cross(right, glm::vec3(0, 1, 0)), 0.0f);
            glm::vec3 figPos((gFigureCell.x + 0.5f) * CELL, heightAt((gFigureCell.x + 0.5f) * CELL),
                             (gFigureCell.y + 0.5f) * CELL);
            model[3] = glm::vec4(figPos, 1.0f);

            sceneShader.setMat4("uModel", model);
            sceneShader.setFloat("uEmissive", 1.0f);
            sceneShader.setFloat("uAlpha", 0.85f);
            sceneShader.setVec3("uTint", glm::vec3(0.55f, 0.55f, 0.55f));
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, texFigure);
            glBindVertexArray(vaoFig);
            glDrawArrays(GL_TRIANGLES, 0, nFig);
            glDisable(GL_BLEND);
            sceneShader.setMat4("uModel", glm::mat4(1.0f));
        }

        // ---- 小地图（右上角）----
        for (int j = 0; j < MH; ++j)
            for (int i = 0; i < MW; ++i)
            {
                size_t o = ((size_t)j * MW + i) * 4;
                bool walk = cellAt(i, j) != 0;
                mapPix[o + 0] = walk ? 188 : 30;
                mapPix[o + 1] = walk ? 178 : 28;
                mapPix[o + 2] = walk ? 142 : 24;
                mapPix[o + 3] = 255;
            }
        glBindTexture(GL_TEXTURE_2D, texMap);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, MW, MH, GL_RGBA, GL_UNSIGNED_BYTE, mapPix.data());

        glDisable(GL_DEPTH_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

        uiShader.use();
        glm::mat4 ortho = glm::ortho(0.0f, (float)fbw, (float)fbh, 0.0f, -1.0f, 1.0f);
        uiShader.setMat4("uProj", ortho);
        glBindVertexArray(vaoUI);

        const float MAP = 210.0f;
        const float PAD = 16.0f;
        float mx = (float)fbw - MAP - PAD;
        float my = PAD;

        // 外框
        uiShader.setInt("uUseTex", 0);
        uiShader.setVec4("uColor", glm::vec4(0.04f, 0.04f, 0.03f, 0.72f));
        uiShader.setVec4("uRect", glm::vec4(mx - 5.0f, my - 5.0f, MAP + 10.0f, MAP + 10.0f));
        glDrawArrays(GL_TRIANGLES, 0, 6);

        // 地图
        uiShader.setInt("uUseTex", 1);
        uiShader.setVec4("uColor", glm::vec4(1.0f));
        uiShader.setVec4("uRect", glm::vec4(mx, my, MAP, MAP));
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texMap);
        uiShader.setInt("uTex", 0);
        glDrawArrays(GL_TRIANGLES, 0, 6);

        // 玩家红点
        float px = mx + (camera.Position.x / (MW * CELL)) * MAP;
        float py = my + (camera.Position.z / (MH * CELL)) * MAP;
        uiShader.setInt("uUseTex", 0);
        uiShader.setVec4("uColor", glm::vec4(0.92f, 0.19f, 0.14f, 1.0f));
        uiShader.setVec4("uRect", glm::vec4(px - 3.0f, py - 3.0f, 6.0f, 6.0f));
        glDrawArrays(GL_TRIANGLES, 0, 6);

        // 朝向短线：正前方 14px
        float yawRad = glm::radians(camera.Yaw);
        float dxs = std::cos(yawRad), dys = std::sin(yawRad);
        float seg = 13.0f;
        // 用一个小旋转四边形近似（保持简单，画成 2x2 的短条 5 段）
        for (int s = 1; s <= 5; ++s)
        {
            float t = (float)s / 5.0f;
            uiShader.setVec4("uColor", glm::vec4(1.0f, 0.95f, 0.85f, 0.9f));
            uiShader.setVec4("uRect", glm::vec4(px + dxs * seg * t - 1.0f, py + dys * seg * t - 1.0f, 2.0f, 2.0f));
            glDrawArrays(GL_TRIANGLES, 0, 6);
        }

        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        glBindVertexArray(0);

        // ---- 标题栏：FPS + 坐标 ----
        fpsAccum += dt;
        ++fpsFrames;
        if (fpsAccum >= 0.25f)
        {
            fpsValue = fpsFrames / fpsAccum;
            fpsAccum = 0.0f;
            fpsFrames = 0;

            char title[160];
            std::snprintf(title, sizeof(title),
                "Backrooms  FPS %.0f  |  Pos (%.2f, %.2f, %.2f)",
                fpsValue, camera.Position.x, camera.Position.y, camera.Position.z);
            glfwSetWindowTitle(window, title);
        }

        glfwSwapBuffers(window);
        glfwPollEvents();

        if (opt.timeout > 0.0f && now > opt.timeout)
            glfwSetWindowShouldClose(window, true);
    }

    glfwTerminate();
    return 0;
}
