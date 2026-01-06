#include <cmath>
#include <vector>
#include <string>
#include <fstream>
#include <sstream>
#include <Windows.h>
#include <gl/GL.H>
#include <gl/GLU.H>
#include <gl/GLUT.H>

#pragma comment(lib, "opengl32.lib")
#pragma comment(lib, "glu32.lib")
#pragma comment(lib, "glut32.lib")

static int g_width = 800;
static int g_height = 600;
static float g_angle = 0.0f;

enum DrawMode
{
    MODE_CUBOID = 0,
    MODE_PLANE = 1,
    MODE_CONE = 2,
    MODE_LIGHT = 3,
    MODE_IMPORT_STL = 4,
    MODE_MESH = 5
};

static DrawMode g_mode = MODE_CUBOID;

// 預設與可調整的下一個物件尺寸
static float g_nextCuboidSx = 2.0f, g_nextCuboidSy = 1.0f, g_nextCuboidSz = 1.0f;
static float g_nextPlaneSx = 2.0f, g_nextPlaneSz = 2.0f; // y 壓根兒為 0
static float g_nextConeRadius = 0.6f, g_nextConeHeight = 1.4f;

// 左鍵拖曳放置狀態
static bool g_leftPlacing = false;
static float g_placeStartX = 0.0f;
static float g_placeStartZ = 0.0f;
static int g_placeShapeIndex = -1; // g_shapes 中的暫存索引

// 目前選取的物件索引；左鍵點擊選取，拖曳移動；Ctrl + 拖曳縮放
static int g_selectedIndex = -1;
static bool g_leftDraggingSelected = false;

// 相機控制狀態
static bool g_rightDragging = false;
static bool g_middleDragging = false;
static int g_lastMouseX = 0;
static int g_lastMouseY = 0;
static bool g_ctrlDown = false;

// 參數：相機軌道與縮放與平移
static bool g_autoRotate = true;
static float g_orbitYaw = 0.0f;    // 水平角度（度）
static float g_orbitPitch = 15.0f; // 垂直角度（度），限制在 [-85, 85]
static float g_orbitRadius = 12.0f; // 與中心距離
static float g_orbitCenterX = 0.0f, g_orbitCenterY = 0.0f, g_orbitCenterZ = 0.0f; // 可平移相機中心

// 主光位置（用於陰影投影與 GL_LIGHT0）
static GLfloat g_light0Pos[4] = { 5.0f, 8.0f, 5.0f, 1.0f };

// 動態光源資料（使用 GL_LIGHT1~GL_LIGHT7）
struct PlacedLight
{
    float x, y, z;
    float amb[4];
    float diff[4];
    float spec[4];
    bool enabled;
};
static std::vector<PlacedLight> g_lights; // 0 使用 LIGHT0 作主光，其餘從此配置
static const int kMaxAdditionalLights = 7; // GL_LIGHT1~GL_LIGHT7

// Mesh 結構與模型清單
struct Mesh
{
    std::vector<float> vertices; // xyz...
    std::vector<float> normals;  // nx ny nz...
};
static std::vector<Mesh> g_meshes;

// PlacedShape 結構與 g_shapes 宣告（若 mode=MODE_MESH，sx=scale，sy/sz unused）
struct PlacedShape
{
    DrawMode mode;
    float x, y, z;
    float sx, sy, sz;
    int meshIndex; // 僅 MODE_MESH 使用
};

static std::vector<PlacedShape> g_shapes;

// Button 結構定義
struct Button
{
    const char* text;
    int x, y, w, h;
    DrawMode mode;
};

static void DeleteSelected()
{
    if (g_selectedIndex >= 0 && g_selectedIndex < static_cast<int>(g_shapes.size()))
    {
        g_shapes.erase(g_shapes.begin() + g_selectedIndex);
        g_selectedIndex = -1;
        g_leftDraggingSelected = false;
        g_leftPlacing = false;
        g_placeShapeIndex = -1;
        glutPostRedisplay();
    }
}

// 更明顯的光照：強化 Diffuse/Specular、材質高光，降低全域環境光，點光加入衰減
static void SetupLighting()
{
    glEnable(GL_LIGHTING);

    // 全域環境光低一點，增加明暗對比
    GLfloat lmAmb[] = { 0.05f, 0.05f, 0.05f, 1.0f };
    glLightModelfv(GL_LIGHT_MODEL_AMBIENT, lmAmb);
    glLightModeli(GL_LIGHT_MODEL_LOCAL_VIEWER, GL_TRUE);

    // 材質高光
    GLfloat matSpec[] = { 0.7f, 0.7f, 0.7f, 1.0f };
    glMaterialfv(GL_FRONT_AND_BACK, GL_SPECULAR, matSpec);
    glMaterialf(GL_FRONT_AND_BACK, GL_SHININESS, 64.0f);

    // 主光（GL_LIGHT0）
    glEnable(GL_LIGHT0);
    GLfloat lightAmb0[] = { 0.10f, 0.10f, 0.10f, 1.0f };
    GLfloat lightDiff0[] = { 1.00f, 1.00f, 0.95f, 1.0f };
    GLfloat lightSpec0[] = { 1.00f, 1.00f, 0.90f, 1.0f };
    glLightfv(GL_LIGHT0, GL_POSITION, g_light0Pos);
    glLightfv(GL_LIGHT0, GL_AMBIENT, lightAmb0);
    glLightfv(GL_LIGHT0, GL_DIFFUSE, lightDiff0);
    glLightfv(GL_LIGHT0, GL_SPECULAR, lightSpec0);
    glLightf(GL_LIGHT0, GL_CONSTANT_ATTENUATION, 0.7f);
    glLightf(GL_LIGHT0, GL_LINEAR_ATTENUATION, 0.02f);
    glLightf(GL_LIGHT0, GL_QUADRATIC_ATTENUATION, 0.0f);

    // 動態點光（GL_LIGHT1~GL_LIGHT7）
    for (int i = 0; i < kMaxAdditionalLights; ++i)
    {
        const GLenum lightId = GL_LIGHT1 + i;
        if (i < static_cast<int>(g_lights.size()) && g_lights[i].enabled)
        {
            const PlacedLight& L = g_lights[i];
            GLfloat pos[] = { L.x, L.y, L.z, 1.0f };
            glEnable(lightId);
            glLightfv(lightId, GL_POSITION, pos);
            glLightfv(lightId, GL_AMBIENT, L.amb);
            glLightfv(lightId, GL_DIFFUSE, L.diff);
            glLightfv(lightId, GL_SPECULAR, L.spec);
            glLightf(lightId, GL_CONSTANT_ATTENUATION, 0.7f);
            glLightf(lightId, GL_LINEAR_ATTENUATION, 0.03f);
            glLightf(lightId, GL_QUADRATIC_ATTENUATION, 0.0f);
        }
        else
        {
            glDisable(lightId);
        }
    }

    glEnable(GL_COLOR_MATERIAL);
    glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
}

// 以軌道相機設定 3D（取代原先固定 lookAt）
static void SetupCamera3D()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    const double aspect = (g_height == 0) ? 1.0
        : static_cast<double>(g_width) / static_cast<double>(g_height);
    gluPerspective(60.0, aspect, 0.1, 100.0);

    // 計算軌道相機位置
    const float yawRad = g_orbitYaw * 3.14159265f / 180.0f;
    const float pitchClamped = (g_orbitPitch < -85.0f) ? -85.0f
        : (g_orbitPitch > 85.0f ? 85.0f : g_orbitPitch);
    const float pitchRad = pitchClamped * 3.14159265f / 180.0f;

    const float cx = g_orbitCenterX, cy = g_orbitCenterY, cz = g_orbitCenterZ;
    const float ex = cx + g_orbitRadius * std::cos(pitchRad) * std::sin(yawRad);
    const float ey = cy + g_orbitRadius * std::sin(pitchRad);
    const float ez = cz + g_orbitRadius * std::cos(pitchRad) * std::cos(yawRad);

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    gluLookAt(ex, ey, ez,  // eye
        cx, cy, cz,        // center
        0.0, 1.0, 0.0);    // up
}

static void SetupCamera2D()
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluOrtho2D(0.0, static_cast<GLdouble>(g_width),
        static_cast<GLdouble>(g_height), 0.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

static void DrawAxis(float len)
{
    glDisable(GL_LIGHTING);
    glBegin(GL_LINES);
    // X - red
    glColor3f(1.0f, 0.0f, 0.0f);
    glVertex3f(0.0f, 0.0f, 0.0f); glVertex3f(len, 0.0f, 0.0f);
    // Y - green
    glColor3f(0.0f, 1.0f, 0.0f);
    glVertex3f(0.0f, 0.0f, 0.0f); glVertex3f(0.0f, len, 0.0f);
    // Z - blue
    glColor3f(0.0f, 0.0f, 1.0f);
    glVertex3f(0.0f, 0.0f, 0.0f); glVertex3f(0.0f, 0.0f, len);
    glEnd();
    glEnable(GL_LIGHTING);
}

// 手工繪製：長方體（中心在原點）
static void DrawCuboid(float sx, float sy, float sz)
{
    const float hx = sx * 0.5f;
    const float hy = sy * 0.5f;
    const float hz = sz * 0.5f;

    glBegin(GL_QUADS);

    // +X 面
    glNormal3f(1.0f, 0.0f, 0.0f);
    glVertex3f(hx, -hy, -hz);
    glVertex3f(hx, -hy, hz);
    glVertex3f(hx, hy, hz);
    glVertex3f(hx, hy, -hz);

    // -X 面
    glNormal3f(-1.0f, 0.0f, 0.0f);
    glVertex3f(-hx, -hy, -hz);
    glVertex3f(-hx, hy, -hz);
    glVertex3f(-hx, hy, hz);
    glVertex3f(-hx, -hy, hz);

    // +Y 面
    glNormal3f(0.0f, 1.0f, 0.0f);
    glVertex3f(-hx, hy, -hz);
    glVertex3f(hx, hy, -hz);
    glVertex3f(hx, hy, hz);
    glVertex3f(-hx, hy, hz);

    // -Y 面
    glNormal3f(0.0f, -1.0f, 0.0f);
    glVertex3f(-hx, -hy, -hz);
    glVertex3f(-hx, -hy, hz);
    glVertex3f(hx, -hy, hz);
    glVertex3f(hx, -hy, -hz);

    // +Z 面
    glNormal3f(0.0f, 0.0f, 1.0f);
    glVertex3f(-hx, -hy, hz);
    glVertex3f(-hx, hy, hz);
    glVertex3f(hx, hy, hz);
    glVertex3f(hx, -hy, hz);

    // -Z 面
    glNormal3f(0.0f, 0.0f, -1.0f);
    glVertex3f(-hx, -hy, -hz);
    glVertex3f(hx, -hy, -hz);
    glVertex3f(hx, hy, -hz);
    glVertex3f(-hx, hy, -hz);

    glEnd();
}

// 手工繪製：平面（X-Z 平面上的矩形，法線朝 +Y）
static void DrawPlane(float sx, float sz)
{
    const float hx = sx * 0.5f;
    const float hz = sz * 0.5f;

    glBegin(GL_QUADS);
    glNormal3f(0.0f, 1.0f, 0.0f);
    glVertex3f(-hx, 0.0f, -hz);
    glVertex3f(hx, 0.0f, -hz);
    glVertex3f(hx, 0.0f, hz);
    glVertex3f(-hx, 0.0f, hz);
    glEnd();
}

// 手工繪製：圓錐（底面在 y=0，尖端在 y=height，法線近似）
static void DrawCone(float radius, float height, int slices)
{
    if (slices < 3) slices = 3;

    // 側面
    glBegin(GL_TRIANGLE_FAN);
    glNormal3f(0.0f, 1.0f, 0.0f);
    glVertex3f(0.0f, height, 0.0f);
    for (int i = 0; i <= slices; ++i)
    {
        const float theta = (static_cast<float>(i) / static_cast<float>(slices))
            * 2.0f * 3.14159265f;
        const float x = radius * std::cos(theta);
        const float z = radius * std::sin(theta);
        const float nx = x;
        const float nz = z;
        const float ny = radius / height;
        const float invLen = 1.0f / std::sqrt(nx * nx + ny * ny + nz * nz);
        glNormal3f(nx * invLen, ny * invLen, nz * invLen);
        glVertex3f(x, 0.0f, z);
    }
    glEnd();

    // 底面
    glBegin(GL_TRIANGLE_FAN);
    glNormal3f(0.0f, -1.0f, 0.0f);
    glVertex3f(0.0f, 0.0f, 0.0f);
    for (int i = 0; i <= slices; ++i)
    {
        const float theta = (static_cast<float>(i) / static_cast<float>(slices))
            * 2.0f * 3.14159265f;
        const float x = radius * std::cos(theta);
        const float z = radius * std::sin(theta);
        glVertex3f(x, 0.0f, z);
    }
    glEnd();
}

// 光源圖示
static void DrawLightGizmo()
{
    glDisable(GL_LIGHTING);
    glColor3f(1.0f, 0.95f, 0.2f);
    glutSolidSphere(0.12, 14, 10);
    glEnable(GL_LIGHTING);
}

static void GetCurrentMatrices(GLdouble model[16], GLdouble proj[16], GLint viewport[4])
{
    glGetDoublev(GL_MODELVIEW_MATRIX, model);
    glGetDoublev(GL_PROJECTION_MATRIX, proj);
    glGetIntegerv(GL_VIEWPORT, viewport);
}

static bool ScreenToWorldRay(int sx, int sy, GLdouble origin[3], GLdouble dir[3])
{
    GLdouble model[16], proj[16];
    GLint viewport[4];
    GetCurrentMatrices(model, proj, viewport);
    const GLdouble winX = static_cast<GLdouble>(sx);
    const GLdouble winY = static_cast<GLdouble>(viewport[3] - sy);
    GLdouble pNear[3], pFar[3];
    if (gluUnProject(winX, winY, 0.0, model, proj, viewport,
        &pNear[0], &pNear[1], &pNear[2]) == GL_FALSE) return false;
    if (gluUnProject(winX, winY, 1.0, model, proj, viewport,
        &pFar[0], &pFar[1], &pFar[2]) == GL_FALSE) return false;
    origin[0] = pNear[0]; origin[1] = pNear[1]; origin[2] = pNear[2];
    dir[0] = pFar[0] - pNear[0]; dir[1] = pFar[1] - pNear[1]; dir[2] = pFar[2] - pNear[2];
    const GLdouble len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
    if (len <= 1e-9) return false;
    dir[0] /= len; dir[1] /= len; dir[2] /= len;
    return true;
}

static bool RayHitGroundY0(const GLdouble origin[3], const GLdouble dir[3], GLdouble hit[3])
{
    if (std::fabs(dir[1]) < 1e-9) return false;
    const GLdouble t = -origin[1] / dir[1];
    if (t < 0.0) return false;
    hit[0] = origin[0] + t * dir[0];
    hit[1] = origin[1] + t * dir[1];
    hit[2] = origin[2] + t * dir[2];
    return true;
}

static bool RayHitScene(const GLdouble origin[3], const GLdouble dir[3], GLdouble hit[3])
{
    bool found = false; GLdouble bestT = 1e100; GLdouble bestHit[3] = { 0, 0, 0 };
    if (std::fabs(dir[1]) > 1e-9)
    {
        const GLdouble t = -origin[1] / dir[1];
        if (t >= 0.0)
        {
            GLdouble phit[3] = { origin[0] + t * dir[0], origin[1] + t * dir[1], origin[2] + t * dir[2] };
            bestT = t; bestHit[0] = phit[0]; bestHit[1] = phit[1]; bestHit[2] = phit[2]; found = true;
        }
    }
    for (const PlacedShape& s : g_shapes)
    {
        if (std::fabs(dir[1]) < 1e-9) continue;
        float topY = 0.0f; float halfX = 0.0f, halfZ = 0.0f;
        switch (s.mode)
        {
        case MODE_CUBOID: topY = s.y + s.sy * 0.5f; halfX = s.sx * 0.5f; halfZ = s.sz * 0.5f; break;
        case MODE_PLANE:  topY = s.y;               halfX = s.sx * 0.5f; halfZ = s.sz * 0.5f; break;
        case MODE_CONE:   topY = s.y + s.sy;        break;
        case MODE_MESH:   topY = s.y + s.sy;        break;
        default: break;
        }
        const GLdouble t = (static_cast<GLdouble>(topY) - origin[1]) / dir[1];
        if (t < 0.0) continue;
        GLdouble phit[3] = { origin[0] + t * dir[0], origin[1] + t * dir[1], origin[2] + t * dir[2] };
        if (s.mode == MODE_CONE)
        {
            const float eps = 0.05f;
            if (std::fabs(static_cast<float>(phit[0]) - s.x) <= eps &&
                std::fabs(static_cast<float>(phit[2]) - s.z) <= eps)
            { if (t < bestT) { bestT = t; bestHit[0] = phit[0]; bestHit[1] = phit[1]; bestHit[2] = phit[2]; found = true; } }
            continue;
        }
        const float localX = static_cast<float>(phit[0]) - s.x;
        const float localZ = static_cast<float>(phit[2]) - s.z;
        if (std::fabs(localX) <= halfX && std::fabs(localZ) <= halfZ)
        { if (t < bestT) { bestT = t; bestHit[0] = phit[0]; bestHit[1] = phit[1]; bestHit[2] = phit[2]; found = true; } }
    }
    if (found) { hit[0] = bestHit[0]; hit[1] = bestHit[1]; hit[2] = bestHit[2]; }
    return found;
}

static void DrawMesh(const Mesh& m)
{
    const bool hasNormals = m.normals.size() == m.vertices.size();
    glBegin(GL_TRIANGLES);
    for (size_t i = 0; i + 2 < m.vertices.size(); i += 3)
    {
        if (hasNormals)
        {
            glNormal3f(m.normals[i + 0], m.normals[i + 1], m.normals[i + 2]);
        }
        glVertex3f(m.vertices[i + 0], m.vertices[i + 1], m.vertices[i + 2]);
    }
    glEnd();
}

static void DrawUI()
{
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
    SetupCamera2D();

    const int btnCount = 5;
    Button buttons[btnCount] = {
        { "Cuboid", 10, 10, 120, 32, MODE_CUBOID },
        { "Plane",  10, 52, 120, 32, MODE_PLANE  },
        { "Cone",   10, 94, 120, 32, MODE_CONE   },
        { "Light",  10, 136,120, 32, MODE_LIGHT  },
        { "Import STL", 10, 178, 120, 32, MODE_IMPORT_STL }
    };

    for (int i = 0; i < btnCount; ++i)
    {
        const Button& b = buttons[i];
        const bool active = (g_mode == b.mode);

        glColor3f(active ? 0.2f : 0.12f, active ? 0.6f : 0.12f, active ? 0.9f : 0.12f);
        glBegin(GL_QUADS);
        glVertex2i(b.x, b.y); glVertex2i(b.x + b.w, b.y);
        glVertex2i(b.x + b.w, b.y + b.h); glVertex2i(b.x, b.y + b.h);
        glEnd();

        glColor3f(0.9f, 0.9f, 0.9f);
        glBegin(GL_LINE_LOOP);
        glVertex2i(b.x, b.y); glVertex2i(b.x + b.w, b.y);
        glVertex2i(b.x + b.w, b.y + b.h); glVertex2i(b.x, b.y + b.h);
        glEnd();

        glColor3f(1.0f, 1.0f, 1.0f);
        int tx = b.x + 10; int ty = b.y + b.h / 2 + 5;
        glRasterPos2i(tx, ty);
        const char* p = b.text; while (*p) { glutBitmapCharacter(GLUT_BITMAP_HELVETICA_18, *p++); }
    }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
}

static void DrawPlacedShapes()
{
    for (size_t i = 0; i < g_shapes.size(); ++i)
    {
        const PlacedShape& s = g_shapes[i];
        const bool isPreview = (g_leftPlacing && static_cast<int>(i) == g_placeShapeIndex);
        const bool isSelected = (static_cast<int>(i) == g_selectedIndex);

        glPushMatrix();
        glTranslatef(s.x, s.y, s.z);
        if (s.mode == MODE_MESH) { glScalef(s.sx, s.sx, s.sx); }

        if (isPreview)
        {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(1.0f, 1.0f, 1.0f, 0.35f);
        }
        else
        {
            glDisable(GL_BLEND);
            if (isSelected) glColor3f(0.9f, 0.95f, 1.0f);
            else glColor3f(1.0f, 1.0f, 1.0f);
        }

        switch (s.mode)
        {
        case MODE_CUBOID: DrawCuboid(s.sx, s.sy, s.sz); break;
        case MODE_PLANE:  DrawPlane(s.sx, s.sz); break;
        case MODE_CONE:   DrawCone(s.sx, s.sy, 48); break;
        case MODE_MESH:
            if (s.meshIndex >= 0 && s.meshIndex < static_cast<int>(g_meshes.size()))
                DrawMesh(g_meshes[s.meshIndex]);
            break;
        default: break;
        }

        glPopMatrix();
    }
    glDisable(GL_BLEND);

    // 畫出光源圖示
    for (const PlacedLight& L : g_lights)
    {
        glPushMatrix();
        glTranslatef(L.x, L.y, L.z);
        DrawLightGizmo();
        glPopMatrix();
    }
}

static void DrawGroundGrid(float halfSize, float step)
{
    glDisable(GL_LIGHTING);
    glColor3f(0.25f, 0.25f, 0.25f);
    glBegin(GL_LINES);
    for (float x = -halfSize; x <= halfSize; x += step)
    { glVertex3f(x, 0.0f, -halfSize); glVertex3f(x, 0.0f,  halfSize); }
    for (float z = -halfSize; z <= halfSize; z += step)
    { glVertex3f(-halfSize, 0.0f, z); glVertex3f( halfSize, 0.0f, z); }
    glEnd();
    glEnable(GL_LIGHTING);
}

// 新增：地面承接平面（供陰影投影）
static void DrawGroundPlane(float halfSize)
{
    glDisable(GL_TEXTURE_2D);
    glColor3f(0.15f, 0.15f, 0.15f);
    glBegin(GL_QUADS);
    glNormal3f(0.0f, 1.0f, 0.0f);
    glVertex3f(-halfSize, 0.0f, -halfSize);
    glVertex3f( halfSize, 0.0f, -halfSize);
    glVertex3f( halfSize, 0.0f,  halfSize);
    glVertex3f(-halfSize, 0.0f,  halfSize);
    glEnd();
}

// 建立平面陰影投影矩陣（plane: Ax+By+Cz+D=0, light: x,y,z,w）
static void BuildShadowMatrix(const float plane[4], const float light[4], float out[16])
{
    const float A = plane[0], B = plane[1], C = plane[2], D = plane[3];
    const float Lx = light[0], Ly = light[1], Lz = light[2], Lw = light[3];
    const float dot = A * Lx + B * Ly + C * Lz + D * Lw;

    // 以 column-major 佈局
    out[0]  = dot - Lx * A; out[4]  = -Lx * B;     out[8]  = -Lx * C;     out[12] = -Lx * D;
    out[1]  = -Ly * A;      out[5]  = dot - Ly * B; out[9]  = -Ly * C;     out[13] = -Ly * D;
    out[2]  = -Lz * A;      out[6]  = -Lz * B;     out[10] = dot - Lz * C; out[14] = -Lz * D;
    out[3]  = -Lw * A;      out[7]  = -Lw * B;     out[11] = -Lw * C;      out[15] = dot - Lw * D;
}

// 只渲染幾何（陰影投影用，不帶顏色/選取/預覽）
static void DrawShapesForShadow()
{
    for (const PlacedShape& s : g_shapes)
    {
        glPushMatrix();
        glTranslatef(s.x, s.y, s.z);
        if (s.mode == MODE_MESH) { glScalef(s.sx, s.sx, s.sx); }
        switch (s.mode)
        {
        case MODE_CUBOID: DrawCuboid(s.sx, s.sy, s.sz); break;
        case MODE_PLANE:  DrawPlane(s.sx, s.sz); break;
        case MODE_CONE:   DrawCone(s.sx, s.sy, 48); break;
        case MODE_MESH:
            if (s.meshIndex >= 0 && s.meshIndex < static_cast<int>(g_meshes.size()))
                DrawMesh(g_meshes[s.meshIndex]);
            break;
        default: break;
        }
        glPopMatrix();
    }
}

// 平面陰影渲染：投影到 y=0 的地面，使用 stencil 限制區域、半透明黑色
static void RenderPlanarShadows()
{
    // 投影至 y=0（平面方程：0x + 1y + 0z + 0 = 0）
    const float plane[4] = { 0.0f, 1.0f, 0.0f, 0.0f };
    float shadowMat[16];
    BuildShadowMatrix(plane, g_light0Pos, shadowMat);

    glDisable(GL_LIGHTING);

    // 用地面幾何建立 stencil 區域
    glEnable(GL_STENCIL_TEST);
    glClear(GL_STENCIL_BUFFER_BIT);
    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);

    // 不寫入顏色，只更新深度與 stencil
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_TRUE);
    DrawGroundPlane(10.0f);

    // 還原顏色寫入，配置 stencil 為 ==1
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glStencilFunc(GL_EQUAL, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);

    // 半透明黑
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE); // 不覆寫深度，避免影子影響後續測試
    glColor4f(0.0f, 0.0f, 0.0f, 0.45f);

    glPushMatrix();
    // 略微往下偏移避免 z-fighting
    glTranslatef(0.0f, -0.0015f, 0.0f);
    glMultMatrixf(shadowMat);
    DrawShapesForShadow();
    glPopMatrix();

    // 還原狀態
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_LIGHTING);
}

static void Display()
{
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    SetupCamera3D();
    SetupLighting();

    DrawAxis(3.0f);

    // 先畫地面承接面，後畫物件，再畫陰影，最後疊格線與 UI
    DrawGroundPlane(10.0f);
    DrawPlacedShapes();
    RenderPlanarShadows();        // 平面陰影
    DrawGroundGrid(10.0f, 1.0f);
    DrawUI();

    glutSwapBuffers();
}

static void Reshape(int w, int h)
{
    g_width = (w <= 0) ? 1 : w;
    g_height = (h <= 0) ? 1 : h;
    glViewport(0, 0, g_width, g_height);
}

static void Idle()
{
    g_angle += 0.1f;
    if (g_angle >= 360.0f) g_angle -= 360.0f;
    glutPostRedisplay();
}

// ===== STL 載入器 =====
static bool IsBinarySTL(std::ifstream& f)
{
    f.seekg(0, std::ios::beg);
    char header[80];
    if (!f.read(header, 80)) return false;
    // ASCII STL 以 "solid" 開頭，binary 不一定；做簡易判斷
    std::string h(header, header + 5);
    f.seekg(0, std::ios::beg);
    return !(h == "solid");
}

static bool LoadBinarySTL(const char* path, Mesh& out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    char header[80];
    f.read(header, 80);
    uint32_t triCount = 0; f.read(reinterpret_cast<char*>(&triCount), 4);
    out.vertices.reserve(triCount * 9);
    out.normals.reserve(triCount * 9);
    for (uint32_t i = 0; i < triCount; ++i)
    {
        float nx, ny, nz; float v[9]; uint16_t attr;
        f.read(reinterpret_cast<char*>(&nx), 4);
        f.read(reinterpret_cast<char*>(&ny), 4);
        f.read(reinterpret_cast<char*>(&nz), 4);
        f.read(reinterpret_cast<char*>(v), 36);
        f.read(reinterpret_cast<char*>(&attr), 2);
        // 三個頂點
        for (int k = 0; k < 9; k += 3)
        {
            out.vertices.push_back(v[k + 0]);
            out.vertices.push_back(v[k + 1]);
            out.vertices.push_back(v[k + 2]);
            out.normals.push_back(nx);
            out.normals.push_back(ny);
            out.normals.push_back(nz);
        }
    }
    return true;
}

static bool LoadAsciiSTL(const char* path, Mesh& out)
{
    std::ifstream f(path);
    if (!f) return false;
    std::string line;
    float nx=0, ny=0, nz=0;
    std::vector<float> verts; verts.reserve(1024);
    std::vector<float> norms; norms.reserve(1024);
    while (std::getline(f, line))
    {
        std::istringstream ss(line);
        std::string tok; ss >> tok;
        if (tok == "facet")
        {
            std::string normal; ss >> normal; // "normal"
            ss >> nx >> ny >> nz;
        }
        else if (tok == "vertex")
        {
            float x, y, z; ss >> x >> y >> z;
            verts.push_back(x); verts.push_back(y); verts.push_back(z);
            norms.push_back(nx); norms.push_back(ny); norms.push_back(nz);
        }
    }
    // STL ASCII 每個 facet 有三個 vertex，已順序推入
    out.vertices = std::move(verts);
    out.normals = std::move(norms);
    return !out.vertices.empty();
}

static bool LoadSTL(const char* path, Mesh& out)
{
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    const bool isBinary = IsBinarySTL(f);
    f.close();
    if (isBinary) return LoadBinarySTL(path, out);
    else return LoadAsciiSTL(path, out);
}

static std::string OpenFileDialogSTL()
{
    char fileName[MAX_PATH] = {0};
    OPENFILENAMEA ofn = {0};
    ofn.lStructSize = sizeof(OPENFILENAMEA);
    ofn.hwndOwner = GetForegroundWindow();
    ofn.lpstrFilter = "STL Files (*.stl)\0*.stl\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile = fileName;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST;
    ofn.lpstrDefExt = "stl";
    if (GetOpenFileNameA(&ofn))
        return std::string(fileName);
    return std::string();
}

static void Keyboard(unsigned char key, int x, int y)
{
    (void)x; (void)y;
    switch (key)
    {
    case 27: exit(0); break;
    case '1': g_mode = MODE_CUBOID; break;
    case '2': g_mode = MODE_PLANE; break;
    case '3': g_mode = MODE_CONE; break;
    case '4': g_mode = MODE_LIGHT; break;
    case '5': g_mode = MODE_IMPORT_STL; break;
    case 'c':
    case 'C': g_shapes.clear(); break;
    default: break;
    }

    if (key >= 'a' && key <= 'z') key += 'A' - 'a';
    if (key == 'Z' && (GetKeyState(VK_CONTROL) & 0x8000))
    {
        if (!g_shapes.empty()) g_shapes.pop_back();
    }
    if (key == 127) { DeleteSelected(); }
}

static void KeyboardUp(unsigned char key, int x, int y)
{
    (void)x; (void)y;
    if (key == 17) { g_ctrlDown = false; }
}

static void KeyboardSpecial(int key, int x, int y)
{
    (void)x; (void)y;
    switch (key)
    {
    case GLUT_KEY_LEFT:  g_orbitYaw -= 2.0f; break;
    case GLUT_KEY_RIGHT: g_orbitYaw += 2.0f; break;
    case GLUT_KEY_UP:    g_orbitPitch += 2.0f; break;
    case GLUT_KEY_DOWN:  g_orbitPitch -= 2.0f; break;
    case GLUT_KEY_PAGE_UP:   g_orbitRadius = (std::max)(2.0f, g_orbitRadius - 0.8f); break;
    case GLUT_KEY_PAGE_DOWN: g_orbitRadius = (std::min)(40.0f, g_orbitRadius + 0.8f); break;
    case GLUT_KEY_F1: g_autoRotate = !g_autoRotate; break;
    case GLUT_KEY_HOME: g_orbitCenterX = 0.0f; g_orbitCenterY = 0.0f; g_orbitCenterZ = 0.0f; break;
#ifdef GLUT_KEY_DELETE
    case GLUT_KEY_DELETE: DeleteSelected(); break;
#endif
    default: break;
    }
    glutPostRedisplay();
}

// 簡易物件命中測試：使用頂面/平面包圍盒，或圓錐底圍半徑
static int HitTestShapeAtPoint(float wx, float wy, float wz)
{
    for (int i = static_cast<int>(g_shapes.size()) - 1; i >= 0; --i)
    {
        const PlacedShape& s = g_shapes[i];
        switch (s.mode)
        {
        case MODE_CUBOID:
        {
            const float topY = s.y + s.sy * 0.5f;
            if (std::fabs(wy - topY) <= 0.05f)
            {
                const float halfX = s.sx * 0.5f;
                const float halfZ = s.sz * 0.5f;
                if (std::fabs(wx - s.x) <= halfX && std::fabs(wz - s.z) <= halfZ)
                    return i;
            }
            break;
        }
        case MODE_PLANE:
        {
            const float halfX = s.sx * 0.5f;
            const float halfZ = s.sz * 0.5f;
            if (std::fabs(wy - s.y) <= 0.05f &&
                std::fabs(wx - s.x) <= halfX &&
                std::fabs(wz - s.z) <= halfZ)
                return i;
            break;
        }
        case MODE_CONE:
        {
            const float baseY = s.y;
            const float dx = wx - s.x;
            const float dz = wz - s.z;
            const float r = std::sqrt(dx * dx + dz * dz);
            if (std::fabs(wy - baseY) <= 0.05f && r <= s.sx + 0.05f)
                return i;
            break;
        }
        case MODE_MESH:
        {
            // 粗略以圓半徑 = scale 作命中（可改為 AABB）
            const float dx = wx - s.x;
            const float dz = wz - s.z;
            const float r = std::sqrt(dx * dx + dz * dz);
            if (std::fabs(wy - s.y) <= 0.2f && r <= s.sx)
                return i;
            break;
        }
        default: break;
        }
    }
    return -1;
}

static void Mouse(int button, int state, int x, int y)
{
    if (button == GLUT_LEFT_BUTTON)
    {
        if (state == GLUT_DOWN)
        {
            const int btnCount = 5;
            Button buttons[btnCount] = {
                { "Cuboid", 10, 10, 120, 32, MODE_CUBOID },
                { "Plane",  10, 52, 120, 32, MODE_PLANE  },
                { "Cone",   10, 94, 120, 32, MODE_CONE   },
                { "Light",  10, 136,120, 32, MODE_LIGHT  },
                { "Import STL", 10, 178, 120, 32, MODE_IMPORT_STL }
            };
            for (int i = 0; i < btnCount; ++i)
            {
                const Button& b = buttons[i];
                if (x >= b.x && x <= (b.x + b.w) && y >= b.y && y <= (b.y + b.h)) { g_mode = b.mode; return; }
            }

            SetupCamera3D();
            GLdouble origin[3], dir[3], hit[3];
            if (ScreenToWorldRay(x, y, origin, dir) && RayHitScene(origin, dir, hit))
            {
                if (g_mode == MODE_LIGHT)
                {
                    if (static_cast<int>(g_lights.size()) < kMaxAdditionalLights)
                    {
                        PlacedLight L{};
                        L.x = static_cast<float>(hit[0]);
                        L.y = static_cast<float>(hit[1]);
                        L.z = static_cast<float>(hit[2]);
                        L.amb[0] = 0.05f; L.amb[1] = 0.05f; L.amb[2] = 0.05f; L.amb[3] = 1.0f;
                        L.diff[0] = 1.0f; L.diff[1] = 0.95f; L.diff[2] = 0.85f; L.diff[3] = 1.0f;
                        L.spec[0] = 0.7f; L.spec[1] = 0.7f; L.spec[2] = 0.6f;  L.spec[3] = 1.0f;
                        L.enabled = true;
                        g_lights.push_back(L);
                        glutPostRedisplay();
                    }
                    return;
                }

                if (g_mode == MODE_IMPORT_STL)
                {
                    std::string path = OpenFileDialogSTL();
                    if (!path.empty())
                    {
                        Mesh m;
                        if (LoadSTL(path.c_str(), m) && !m.vertices.empty())
                        {
                            // 規範化尺度（使模型大小約 1 單位）
                            float minX=1e9f,minY=1e9f,minZ=1e9f,maxX=-1e9f,maxY=-1e9f,maxZ=-1e9f;
                            for (size_t i=0;i<m.vertices.size();i+=3){minX=(std::min)(minX,m.vertices[i]);maxX=(std::max)(maxX,m.vertices[i]);minY=(std::min)(minY,m.vertices[i+1]);maxY=(std::max)(maxY,m.vertices[i+1]);minZ=(std::min)(minZ,m.vertices[i+2]);maxZ=(std::max)(maxZ,m.vertices[i+2]);}
                            const float sizeX = maxX-minX, sizeY = maxY-minY, sizeZ = maxZ-minZ;
                            const float maxSize = (std::max)((std::max)(sizeX,sizeY),sizeZ);
                            const float inv = (maxSize>1e-6f)? (1.0f/maxSize) : 1.0f;
                            for (size_t i=0;i<m.vertices.size();i+=3){m.vertices[i]=(m.vertices[i]-(minX+maxX)*0.5f)*inv; m.vertices[i+1]=(m.vertices[i+1]-(minY+maxY)*0.5f)*inv; m.vertices[i+2]=(m.vertices[i+2]-(minZ+maxZ)*0.5f)*inv;}
                            int meshIdx = static_cast<int>(g_meshes.size());
                            g_meshes.push_back(std::move(m));
                            PlacedShape s{}; s.mode = MODE_MESH; s.meshIndex = meshIdx; s.sx = 1.5f; s.sy = 0.0f; s.sz = 0.0f;
                            s.x = static_cast<float>(hit[0]); s.y = static_cast<float>(hit[1]); s.z = static_cast<float>(hit[2]);
                            g_shapes.push_back(s);
                            g_mode = MODE_MESH; // 之後可選取/拖曳
                            glutPostRedisplay();
                        }
                    }
                    return;
                }

                const int hitIndex = HitTestShapeAtPoint(static_cast<float>(hit[0]),
                    static_cast<float>(hit[1]), static_cast<float>(hit[2]));
                if (hitIndex >= 0 && !g_leftPlacing)
                { g_selectedIndex = hitIndex; g_leftDraggingSelected = true; return; }

                PlacedShape s{}; s.mode = g_mode; s.meshIndex = -1;
                g_placeStartX = static_cast<float>(hit[0]);
                g_placeStartZ = static_cast<float>(hit[2]);
                switch (g_mode)
                {
                case MODE_CUBOID:
                    s.sx = g_nextCuboidSx; s.sy = g_nextCuboidSy; s.sz = g_nextCuboidSz;
                    s.x = g_placeStartX; s.y = static_cast<float>(hit[1]) + s.sy * 0.5f; s.z = g_placeStartZ;
                    break;
                case MODE_PLANE:
                    s.sx = g_nextPlaneSx; s.sy = 0.0f; s.sz = g_nextPlaneSz;
                    s.x = g_placeStartX; s.y = static_cast<float>(hit[1]) + 0.001f; s.z = g_placeStartZ;
                    break;
                case MODE_CONE:
                    s.sx = g_nextConeRadius; s.sy = g_nextConeHeight; s.sz = 0.0f;
                    s.x = g_placeStartX; s.y = static_cast<float>(hit[1]); s.z = g_placeStartZ;
                    break;
                default: break;
                }
                g_placeShapeIndex = static_cast<int>(g_shapes.size());
                g_shapes.push_back(s); g_leftPlacing = true; g_selectedIndex = -1;
            }
        }
        else if (state == GLUT_UP)
        { g_leftPlacing = false; g_placeShapeIndex = -1; g_leftDraggingSelected = false; }
    }
    else if (button == GLUT_RIGHT_BUTTON)
    {
        if (state == GLUT_DOWN) { g_rightDragging = true; g_lastMouseX = x; g_lastMouseY = y; g_autoRotate = false; }
        else if (state == GLUT_UP) { g_rightDragging = false; }
    }
    else if (button == GLUT_MIDDLE_BUTTON)
    {
        if (state == GLUT_DOWN) { g_middleDragging = true; g_lastMouseX = x; g_lastMouseY = y; }
        else if (state == GLUT_UP) { g_middleDragging = false; }
    }
}

static void Motion(int x, int y)
{
    // 中鍵拖曳：平移相機中心
    if (g_middleDragging)
    {
        const int dx = x - g_lastMouseX;
        const int dy = y - g_lastMouseY;
        g_lastMouseX = x;
        g_lastMouseY = y;
        const float panSpeed = 0.02f * g_orbitRadius;
        const float yawRad = g_orbitYaw * 3.14159265f / 180.0f;
        const float rightX = std::cos(yawRad);
        const float rightZ = -std::sin(yawRad);
        const float fwdX = std::sin(yawRad);
        const float fwdZ = std::cos(yawRad);
        g_orbitCenterX -= (rightX * dx + fwdX * dy) * panSpeed;
        g_orbitCenterZ -= (rightZ * dx + fwdZ * dy) * panSpeed;
        glutPostRedisplay();
    }

    if (g_rightDragging)
    {
        const int dx = x - g_lastMouseX;
        const int dy = y - g_lastMouseY;
        g_lastMouseX = x;
        g_lastMouseY = y;

        if (GetKeyState(VK_SHIFT) & 0x8000)
        {
            const float panSpeed = 0.02f * g_orbitRadius;
            const float yawRad = g_orbitYaw * 3.14159265f / 180.0f;
            const float rightX = std::cos(yawRad);
            const float rightZ = -std::sin(yawRad);
            const float fwdX = std::sin(yawRad);
            const float fwdZ = std::cos(yawRad);
            g_orbitCenterX -= (rightX * dx + fwdX * dy) * panSpeed;
            g_orbitCenterZ -= (rightZ * dx + fwdZ * dy) * panSpeed;
        }
        else
        {
            g_orbitYaw += static_cast<float>(dx) * 0.3f;
            g_orbitPitch -= static_cast<float>(dy) * 0.3f;
            if (g_orbitYaw >= 360.0f) g_orbitYaw -= 360.0f;
            if (g_orbitYaw < 0.0f) g_orbitYaw += 360.0f;
        }

        glutPostRedisplay();
    }

    // 選取物件拖曳移動或縮放
    if (g_leftDraggingSelected && g_selectedIndex >= 0 && g_selectedIndex < static_cast<int>(g_shapes.size()))
    {
        SetupCamera3D(); GLdouble origin[3], dir[3], hit[3];
        if (ScreenToWorldRay(x, y, origin, dir) && RayHitScene(origin, dir, hit))
        {
            PlacedShape& s = g_shapes[g_selectedIndex];
            const float hx = static_cast<float>(hit[0]);
            const float hz = static_cast<float>(hit[2]);
            if (GetKeyState(VK_CONTROL) & 0x8000)
            {
                const float dx = hx - s.x, dz = hz - s.z;
                const float adx = std::fabs(dx), adz = std::fabs(dz);
                const float dist = std::sqrt(dx * dx + dz * dz);
                switch (s.mode)
                {
                case MODE_CUBOID:
                    s.sx = (std::max)(0.2f, adx * 2.0f);
                    s.sz = (std::max)(0.2f, adz * 2.0f);
                    s.y = s.sy * 0.5f + (s.y - s.sy * 0.5f);
                    break;
                case MODE_PLANE:
                    s.sx = (std::max)(0.2f, adx * 2.0f);
                    s.sz = (std::max)(0.2f, adz * 2.0f);
                    break;
                case MODE_CONE:
                    s.sx = (std::max)(0.1f, dist);
                    s.sy = (std::max)(0.2f, s.sx * 2.0f);
                    break;
                case MODE_MESH:
                    s.sx = (std::max)(0.05f, dist * 0.2f);
                    break;
                default: break;
                }
            }
            else
            {
                s.x = hx; s.z = hz;
                switch (s.mode)
                {
                case MODE_CUBOID: s.y = static_cast<float>(hit[1]) + s.sy * 0.5f; break;
                case MODE_PLANE:  s.y = static_cast<float>(hit[1]) + 0.001f; break;
                case MODE_CONE:   s.y = static_cast<float>(hit[1]); break;
                case MODE_MESH:   s.y = static_cast<float>(hit[1]); break;
                default: break;
                }
            }
            glutPostRedisplay();
        }
    }

    // 放置預覽拖曵調整大小（原邏輯）
    if (g_leftPlacing && g_placeShapeIndex >= 0 && g_placeShapeIndex < static_cast<int>(g_shapes.size()))
    {
        SetupCamera3D(); GLdouble origin[3], dir[3], hit[3];
        if (ScreenToWorldRay(x, y, origin, dir) && RayHitScene(origin, dir, hit))
        {
            float hx = static_cast<float>(hit[0]), hz = static_cast<float>(hit[2]);
            float dx = hx - g_placeStartX, dz = hz - g_placeStartZ;
            float adx = std::fabs(dx), adz = std::fabs(dz);
            float dist = std::sqrt(dx * dx + dz * dz);
            PlacedShape& s = g_shapes[g_placeShapeIndex];
            switch (s.mode)
            {
            case MODE_CUBOID:
                s.sx = (std::max)(0.2f, adx * 2.0f);
                s.sz = (std::max)(0.2f, adz * 2.0f);
                s.y = static_cast<float>(hit[1]) + s.sy * 0.5f;
                break;
            case MODE_PLANE:
                s.sx = (std::max)(0.2f, adx * 2.0f);
                s.sz = (std::max)(0.2f, adz * 2.0f);
                s.y = static_cast<float>(hit[1]) + 0.001f;
                break;
            case MODE_CONE:
                s.sx = (std::max)(0.1f, dist);
                s.sy = (std::max)(0.2f, s.sx * 2.0f);
                s.y = static_cast<float>(hit[1]);
                break;
            default: break;
            }
            glutPostRedisplay();
        }
    }
}

int main(int argc, char** argv)
{
    glutInit(&argc, argv);
    // 啟用 stencil buffer 以支援平面陰影
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGBA | GLUT_DEPTH | GLUT_STENCIL);
    glutInitWindowSize(g_width, g_height);
    glutInitWindowPosition(100, 100);
    glutCreateWindow("Unity-like Drawing: Click to Place Shapes (Shadows + STL Import)");

    glEnable(GL_DEPTH_TEST);
    glClearColor(0.08f, 0.08f, 0.1f, 1.0f);
    glClearStencil(0);

    glutDisplayFunc(Display);
    glutReshapeFunc(Reshape);
    glutIdleFunc(Idle);
    glutKeyboardFunc(Keyboard);
    glutMouseFunc(Mouse);
    glutKeyboardUpFunc(KeyboardUp);
    glutSpecialFunc(KeyboardSpecial);
    glutMotionFunc(Motion);

    glutMainLoop();
    return 0;
}
