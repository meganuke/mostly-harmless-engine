#include "BlendFile.h"

#include "ProjectFolder.h"

#include "MostlyHarmless/AnimationClip.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Paths.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{

bool& constraintSolve()
{
    static bool enabled = true;
    return enabled;
}

void note(std::string& warning, const std::string& text)
{
    if (text.empty())
    {
        return;
    }
    if (!warning.empty())
    {
        warning.push_back(' ');
    }
    warning += text;
}

std::string baseName(const std::string& dna)
{
    std::string core = dna;
    if (core.size() > 2 && core[0] == '(' && core[1] == '*')
    {
        const std::size_t end = core.find(')');
        if (end != std::string::npos)
        {
            core = core.substr(2, end - 2);
        }
    }
    const std::size_t bracket = core.find('[');
    if (bracket != std::string::npos)
    {
        core.resize(bracket);
    }
    std::string out;
    out.reserve(core.size());
    for (char c : core)
    {
        if (c != '*' && c != '(' && c != ')' && c != ' ')
        {
            out.push_back(c);
        }
    }
    return out;
}

int arrayProduct(const std::string& name)
{
    int product = 1;
    std::size_t i = 0;
    while (i < name.size())
    {
        const std::size_t open = name.find('[', i);
        if (open == std::string::npos)
        {
            break;
        }
        const std::size_t close = name.find(']', open);
        if (close == std::string::npos)
        {
            break;
        }
        int value = 0;
        for (std::size_t c = open + 1; c < close; ++c)
        {
            if (name[c] < '0' || name[c] > '9')
            {
                return product;
            }
            value = value * 10 + (name[c] - '0');
        }
        product *= value > 0 ? value : 1;
        i = close + 1;
    }
    return product;
}

mh::vector3 transformPoint(const mh::Matrix4& matrix, const mh::vector3& point)
{
    return {
        matrix.m[0] * point.x + matrix.m[4] * point.y + matrix.m[8] * point.z + matrix.m[12],
        matrix.m[1] * point.x + matrix.m[5] * point.y + matrix.m[9] * point.z + matrix.m[13],
        matrix.m[2] * point.x + matrix.m[6] * point.y + matrix.m[10] * point.z + matrix.m[14]};
}

void decomposeBind(const mh::Matrix4& matrix, mh::vector3& position, mh::quaternion& rotation, mh::vector3& scale)
{
    position = {matrix.m[12], matrix.m[13], matrix.m[14]};
    mh::vector3 x{matrix.m[0], matrix.m[1], matrix.m[2]};
    mh::vector3 y{matrix.m[4], matrix.m[5], matrix.m[6]};
    mh::vector3 z{matrix.m[8], matrix.m[9], matrix.m[10]};
    const float determinant = mh::dot(x, mh::cross(y, z));
    scale = {x.length(), y.length(), z.length()};
    if (determinant < 0.f)
    {
        scale.x = -scale.x;
        x = -x;
    }
    auto unit = [](const mh::vector3& column, float length) {
        if (std::fabs(length) <= 1.0e-8f)
        {
            return mh::vector3{};
        }
        return column * (1.f / length);
    };
    const mh::vector3 rx = unit(x, scale.x);
    const mh::vector3 ry = unit(y, scale.y);
    const mh::vector3 rz = unit(z, scale.z);
    mh::Matrix4 linear = mh::Matrix4::identity();
    linear.m[0] = rx.x;
    linear.m[1] = rx.y;
    linear.m[2] = rx.z;
    linear.m[4] = ry.x;
    linear.m[5] = ry.y;
    linear.m[6] = ry.z;
    linear.m[8] = rz.x;
    linear.m[9] = rz.y;
    linear.m[10] = rz.z;
    rotation = mh::quaternion::fromMatrix(linear).normalized();
}

mh::Matrix4 quatToMat(float w, float x, float y, float z)
{
    mh::Matrix4 m = mh::Matrix4::identity();
    const float len2 = w * w + x * x + y * y + z * z;
    if (len2 < 1.0e-12f)
    {
        return m;
    }
    const float inv = 1.f / std::sqrt(len2);
    w *= inv;
    x *= inv;
    y *= inv;
    z *= inv;
    const double q0 = 1.4142135623730951 * static_cast<double>(w);
    const double q1 = 1.4142135623730951 * static_cast<double>(x);
    const double q2 = 1.4142135623730951 * static_cast<double>(y);
    const double q3 = 1.4142135623730951 * static_cast<double>(z);
    const double qda = q0 * q1;
    const double qdb = q0 * q2;
    const double qdc = q0 * q3;
    const double qaa = q1 * q1;
    const double qab = q1 * q2;
    const double qac = q1 * q3;
    const double qbb = q2 * q2;
    const double qbc = q2 * q3;
    const double qcc = q3 * q3;
    m.m[0] = static_cast<float>(1.0 - qbb - qcc);
    m.m[1] = static_cast<float>(qdc + qab);
    m.m[2] = static_cast<float>(-qdb + qac);
    m.m[4] = static_cast<float>(-qdc + qab);
    m.m[5] = static_cast<float>(1.0 - qaa - qcc);
    m.m[6] = static_cast<float>(qda + qbc);
    m.m[8] = static_cast<float>(qdb + qac);
    m.m[9] = static_cast<float>(-qda + qbc);
    m.m[10] = static_cast<float>(1.0 - qaa - qbb);
    return m;
}

mh::Matrix4 eulToMat(float x, float y, float z)
{
    const double ci = std::cos(x);
    const double cj = std::cos(y);
    const double ch = std::cos(z);
    const double si = std::sin(x);
    const double sj = std::sin(y);
    const double sh = std::sin(z);
    const double cc = ci * ch;
    const double cs = ci * sh;
    const double sc = si * ch;
    const double ss = si * sh;
    mh::Matrix4 m = mh::Matrix4::identity();
    m.m[0] = static_cast<float>(cj * ch);
    m.m[4] = static_cast<float>(sj * sc - cs);
    m.m[8] = static_cast<float>(sj * cc + ss);
    m.m[1] = static_cast<float>(cj * sh);
    m.m[5] = static_cast<float>(sj * ss + cc);
    m.m[9] = static_cast<float>(sj * cs - sc);
    m.m[2] = static_cast<float>(-sj);
    m.m[6] = static_cast<float>(cj * si);
    m.m[10] = static_cast<float>(cj * ci);
    return m;
}

void eulPair(const mh::Matrix4& m, float a[3], float b[3])
{
    const float cy = std::sqrt(m.m[0] * m.m[0] + m.m[1] * m.m[1]);
    if (cy > 16.f * 1.19209290e-7f)
    {
        a[0] = std::atan2(m.m[6], m.m[10]);
        a[1] = std::atan2(-m.m[2], cy);
        a[2] = std::atan2(m.m[1], m.m[0]);
        b[0] = std::atan2(-m.m[6], -m.m[10]);
        b[1] = std::atan2(-m.m[2], -cy);
        b[2] = std::atan2(-m.m[1], -m.m[0]);
    }
    else
    {
        a[0] = std::atan2(-m.m[9], m.m[5]);
        a[1] = std::atan2(-m.m[2], cy);
        a[2] = 0.f;
        b[0] = a[0];
        b[1] = a[1];
        b[2] = a[2];
    }
}

void compatibleEul(float eul[3], const float oldRot[3])
{
    const float piThresh = 5.1f;
    const float pi2 = 6.28318530718f;
    float delta[3];
    for (int i = 0; i < 3; ++i)
    {
        delta[i] = eul[i] - oldRot[i];
        if (delta[i] > piThresh)
        {
            eul[i] -= std::floor((delta[i] / pi2) + 0.5f) * pi2;
            delta[i] = eul[i] - oldRot[i];
        }
        else if (delta[i] < -piThresh)
        {
            eul[i] += std::floor((-delta[i] / pi2) + 0.5f) * pi2;
            delta[i] = eul[i] - oldRot[i];
        }
    }
    if (std::fabs(delta[0]) > 3.2f && std::fabs(delta[1]) < 1.6f && std::fabs(delta[2]) < 1.6f)
    {
        eul[0] += delta[0] > 0.f ? -pi2 : pi2;
    }
    if (std::fabs(delta[1]) > 3.2f && std::fabs(delta[2]) < 1.6f && std::fabs(delta[0]) < 1.6f)
    {
        eul[1] += delta[1] > 0.f ? -pi2 : pi2;
    }
    if (std::fabs(delta[2]) > 3.2f && std::fabs(delta[0]) < 1.6f && std::fabs(delta[1]) < 1.6f)
    {
        eul[2] += delta[2] > 0.f ? -pi2 : pi2;
    }
}

void matToEul(const mh::Matrix4& matrix, float eul[3])
{
    float a[3];
    float b[3];
    eulPair(matrix, a, b);
    const float da = std::fabs(a[0]) + std::fabs(a[1]) + std::fabs(a[2]);
    const float db = std::fabs(b[0]) + std::fabs(b[1]) + std::fabs(b[2]);
    const float* pick = da > db ? b : a;
    eul[0] = pick[0];
    eul[1] = pick[1];
    eul[2] = pick[2];
}

void matToCompatibleEul(const mh::Matrix4& matrix, const float oldRot[3], float eul[3])
{
    float a[3];
    float b[3];
    eulPair(matrix, a, b);
    compatibleEul(a, oldRot);
    compatibleEul(b, oldRot);
    float da = 0.f;
    float db = 0.f;
    for (int i = 0; i < 3; ++i)
    {
        const float ad = a[i] - oldRot[i];
        const float bd = b[i] - oldRot[i];
        da += ad * ad;
        db += bd * bd;
    }
    const float* pick = da > db ? b : a;
    eul[0] = pick[0];
    eul[1] = pick[1];
    eul[2] = pick[2];
}

void rotateEul(float eul[3], int axis, float angle)
{
    float extra[3] = {0.f, 0.f, 0.f};
    if (axis >= 0 && axis < 3)
    {
        extra[axis] = angle;
    }
    const mh::Matrix4 spun = eulToMat(eul[0], eul[1], eul[2]) * eulToMat(extra[0], extra[1], extra[2]);
    matToEul(spun, eul);
}

mh::Matrix4 normalized3(const mh::Matrix4& matrix)
{
    mh::vector3 x{matrix.m[0], matrix.m[1], matrix.m[2]};
    mh::vector3 y{matrix.m[4], matrix.m[5], matrix.m[6]};
    mh::vector3 z{matrix.m[8], matrix.m[9], matrix.m[10]};
    if (x.lengthSquared() > 1.0e-12f)
    {
        x = x.normalized();
    }
    if (y.lengthSquared() > 1.0e-12f)
    {
        y = y.normalized();
    }
    if (z.lengthSquared() > 1.0e-12f)
    {
        z = z.normalized();
    }
    mh::Matrix4 out = mh::Matrix4::identity();
    out.m[0] = x.x;
    out.m[1] = x.y;
    out.m[2] = x.z;
    out.m[4] = y.x;
    out.m[5] = y.y;
    out.m[6] = y.z;
    out.m[8] = z.x;
    out.m[9] = z.y;
    out.m[10] = z.z;
    return out;
}

mh::Matrix4 toEngine(const mh::Matrix4& src, ModelAxis axis, float scale)
{
    const bool zUp = axis == ModelAxis::BlenderZUp;
    const mh::Matrix4 basis = zUp ? mh::Matrix4::rotationX(-90.f) : mh::Matrix4::identity();
    const mh::Matrix4 basisInverse = zUp ? mh::Matrix4::rotationX(90.f) : mh::Matrix4::identity();
    const float safe = scale > 1.0e-8f ? scale : 1.f;
    return mh::Matrix4::scale({safe, safe, safe}) * basis * src * basisInverse *
           mh::Matrix4::scale({1.f / safe, 1.f / safe, 1.f / safe});
}

mh::vector3 axisPoint(const mh::vector3& point, ModelAxis axis)
{
    if (axis != ModelAxis::BlenderZUp)
    {
        return point;
    }
    return transformPoint(mh::Matrix4::rotationX(-90.f), point);
}

float quatDot(const mh::quaternion& a, const mh::quaternion& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

bool sameVec(const mh::vector3& a, const mh::vector3& b)
{
    return std::fabs(a.x - b.x) < 1.0e-4f && std::fabs(a.y - b.y) < 1.0e-4f && std::fabs(a.z - b.z) < 1.0e-4f;
}

std::string idName(const std::string& raw)
{
    if (raw.size() > 2)
    {
        return raw.substr(2);
    }
    return raw;
}

std::string sanitizeClip(const std::string& name)
{
    std::string out;
    out.reserve(name.size());
    for (unsigned char c : name)
    {
        if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_' || c == '-')
        {
            out.push_back(static_cast<char>(c));
        }
        else
        {
            out.push_back('_');
        }
    }
    if (out.empty())
    {
        out = "clip";
    }
    return out;
}

std::string swapSide(const std::string& name)
{
    auto ends = [&](const char* suffix) {
        const std::size_t n = std::strlen(suffix);
        return name.size() >= n && name.compare(name.size() - n, n, suffix) == 0;
    };
    if (ends(".L"))
    {
        return name.substr(0, name.size() - 2) + ".R";
    }
    if (ends(".R"))
    {
        return name.substr(0, name.size() - 2) + ".L";
    }
    if (ends("_L"))
    {
        return name.substr(0, name.size() - 2) + "_R";
    }
    if (ends("_R"))
    {
        return name.substr(0, name.size() - 2) + "_L";
    }
    return name;
}

std::string relativeTo(const std::filesystem::path& root, const std::filesystem::path& file)
{
    std::error_code ec;
    const std::filesystem::path relative = std::filesystem::relative(file, root, ec);
    if (ec)
    {
        return mh::pathToUtf8(file.filename());
    }
    return relative.generic_string();
}

bool sameFile(const std::filesystem::path& a, const std::filesystem::path& b)
{
    std::error_code ec;
    if (!std::filesystem::exists(b, ec) || ec)
    {
        return false;
    }
    const auto sizeA = std::filesystem::file_size(a, ec);
    if (ec)
    {
        return false;
    }
    const auto sizeB = std::filesystem::file_size(b, ec);
    if (ec || sizeA != sizeB)
    {
        return false;
    }
    std::ifstream fa(a, std::ios::binary);
    std::ifstream fb(b, std::ios::binary);
    if (!fa || !fb)
    {
        return false;
    }
    char ba[4096];
    char bb[4096];
    while (fa && fb)
    {
        fa.read(ba, sizeof(ba));
        fb.read(bb, sizeof(bb));
        if (fa.gcount() != fb.gcount() || std::memcmp(ba, bb, static_cast<std::size_t>(fa.gcount())) != 0)
        {
            return false;
        }
        if (fa.gcount() == 0)
        {
            break;
        }
    }
    return true;
}

struct Field
{
    int offset = -1;
    int size = 0;
    bool pointer = false;
    bool ok = false;
};

struct CurveKey
{
    float frame = 0.f;
    float value = 0.f;
    float leftX = 0.f;
    float leftY = 0.f;
    float rightX = 0.f;
    float rightY = 0.f;
    int ipo = 2;
};

struct Curve
{
    int bone = -1;
    int property = 0;
    int index = 0;
    std::vector<CurveKey> keys;
};

struct Constraint
{
    int type = 0;
    int flag = 0;
    int ownSpace = 1;
    int targetSpace = 1;
    float enforce = 1.f;
    int rootBone = 0;
    int iterations = 0;
    float poleAngle = 0.f;
    int rotFlag = 0;
    int mix = 0;
    int eulerOrder = 0;
    bool useTail = true;
    std::string subtarget;
    std::string poleSubtarget;
};

struct Bone
{
    std::string name;
    int parent = -1;
    int flag = 0;
    int inherit = 0;
    float length = 0.f;
    mh::Matrix4 arm = mh::Matrix4::identity();
    std::uint64_t address = 0;
    std::vector<Constraint> constraints;
};

struct Action
{
    std::string name;
    std::vector<Curve> curves;
};

struct Corner
{
    mh::Vertex vertex;
    int bones[4] = {-1, -1, -1, -1};
    float weights[4] = {};
};

class BlendDoc
{
public:
    std::string error;
    std::vector<std::uint8_t> bytes;
    int pointerSize = 8;

    struct Block
    {
        std::uint64_t address = 0;
        int sdna = 0;
        int count = 0;
        int data = 0;
        int size = 0;
    };
    struct Range
    {
        std::uint64_t address = 0;
        std::uint64_t end = 0;
        int data = 0;
        int block = 0;
    };
    struct DnaField
    {
        int type = 0;
        int name = 0;
    };
    struct DnaStruct
    {
        int type = 0;
        std::vector<DnaField> fields;
    };

    std::vector<Block> blocks;
    std::vector<Range> ranges;
    std::vector<std::string> names;
    std::vector<std::string> types;
    std::vector<int> typeLengths;
    std::vector<DnaStruct> structs;
    std::unordered_map<std::string, int> structOf;
    std::unordered_map<std::string, std::unordered_map<std::string, Field>> fieldCache;
    std::vector<int> typeAlign;

    bool need(int offset, int count)
    {
        if (offset < 0 || count < 0 ||
            static_cast<std::size_t>(offset) + static_cast<std::size_t>(count) > bytes.size())
        {
            if (error.empty())
            {
                error = "Unexpected end of .blend";
            }
            return false;
        }
        return true;
    }

    int readI32(int offset)
    {
        if (!need(offset, 4))
        {
            return 0;
        }
        std::int32_t value = 0;
        std::memcpy(&value, bytes.data() + offset, 4);
        return value;
    }

    std::uint32_t readU32(int offset)
    {
        if (!need(offset, 4))
        {
            return 0;
        }
        std::uint32_t value = 0;
        std::memcpy(&value, bytes.data() + offset, 4);
        return value;
    }

    std::uint64_t readU64(int offset)
    {
        if (!need(offset, 8))
        {
            return 0;
        }
        std::uint64_t value = 0;
        std::memcpy(&value, bytes.data() + offset, 8);
        return value;
    }

    std::uint64_t readPtr(int offset)
    {
        return pointerSize == 8 ? readU64(offset) : readU32(offset);
    }

    int readI16(int offset)
    {
        if (!need(offset, 2))
        {
            return 0;
        }
        std::int16_t value = 0;
        std::memcpy(&value, bytes.data() + offset, 2);
        return value;
    }

    float readF32(int offset)
    {
        if (!need(offset, 4))
        {
            return 0.f;
        }
        float value = 0.f;
        std::memcpy(&value, bytes.data() + offset, 4);
        return value;
    }

    std::string readChars(int offset, int length)
    {
        std::string out;
        for (int i = 0; i < length; ++i)
        {
            if (!need(offset + i, 1))
            {
                break;
            }
            const char c = static_cast<char>(bytes[static_cast<std::size_t>(offset + i)]);
            if (c == 0)
            {
                break;
            }
            out.push_back(c);
        }
        return out;
    }

    std::string readCString(std::uint64_t address, int limit)
    {
        int offset = 0;
        int sdna = 0;
        int avail = 0;
        if (!locate(address, offset, sdna, avail) || avail <= 0)
        {
            return {};
        }
        return readChars(offset, std::min(limit, avail));
    }

    bool locate(std::uint64_t address, int& offset, int& sdna, int& avail) const
    {
        if (address == 0 || ranges.empty())
        {
            return false;
        }
        int lo = 0;
        int hi = static_cast<int>(ranges.size());
        while (lo < hi)
        {
            const int mid = (lo + hi) / 2;
            if (ranges[static_cast<std::size_t>(mid)].address <= address)
            {
                lo = mid + 1;
            }
            else
            {
                hi = mid;
            }
        }
        if (lo == 0)
        {
            return false;
        }
        const Range& range = ranges[static_cast<std::size_t>(lo - 1)];
        if (address < range.address || address >= range.end)
        {
            return false;
        }
        offset = range.data + static_cast<int>(address - range.address);
        avail = static_cast<int>(range.end - address);
        sdna = blocks[static_cast<std::size_t>(range.block)].sdna;
        return true;
    }

    bool load(const std::filesystem::path& path)
    {
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            error = "Could not open " + mh::pathToUtf8(path.filename());
            return false;
        }
        file.seekg(0, std::ios::end);
        const auto size = file.tellg();
        if (size < 12)
        {
            error = "Not a .blend file";
            return false;
        }
        file.seekg(0, std::ios::beg);
        bytes.resize(static_cast<std::size_t>(size));
        file.read(reinterpret_cast<char*>(bytes.data()), size);
        if (!file)
        {
            error = "Could not read " + mh::pathToUtf8(path.filename());
            return false;
        }
        if (bytes.size() >= 4 && bytes[0] == 0x28 && bytes[1] == 0xb5 && bytes[2] == 0x2f && bytes[3] == 0xfd)
        {
            error = "Compressed .blend is not supported: save it with Compress off";
            return false;
        }
        if (bytes.size() >= 2 && bytes[0] == 0x1f && bytes[1] == 0x8b)
        {
            error = "Compressed .blend is not supported";
            return false;
        }
        if (bytes.size() < 12 || std::memcmp(bytes.data(), "BLENDER", 7) != 0)
        {
            error = "Not a .blend file";
            return false;
        }
        // Blender 5.0 and later: "BLENDER17-01v0502". Two digits say how long this header
        // is, then the pointer mark, the number of the file format, and the version. The
        // files are little-endian with 8-byte pointers, and a block's header has 8-byte
        // sizes: code, struct number, old address, bytes, count.
        const bool large = bytes[7] >= '0' && bytes[7] <= '9';
        int cursor = 12;
        if (large)
        {
            if (bytes.size() < 17 || bytes[8] < '0' || bytes[8] > '9' || bytes[9] != '-' || bytes[12] != 'v')
            {
                error = "Not a .blend file";
                return false;
            }
            const int fileFormat = (bytes[10] - '0') * 10 + (bytes[11] - '0');
            if (fileFormat != 1)
            {
                error = "This .blend is of a file format the reader does not know (" + std::to_string(fileFormat) + ")";
                return false;
            }
            pointerSize = 8;
            cursor = (bytes[7] - '0') * 10 + (bytes[8] - '0');
        }
        else
        {
            if (bytes[7] != '-' && bytes[7] != '_')
            {
                error = "Not a .blend file";
                return false;
            }
            if (bytes[8] != 'v')
            {
                error = "Big-endian .blend is not supported";
                return false;
            }
            pointerSize = bytes[7] == '-' ? 8 : 4;
        }
        const int header = large ? 32 : (pointerSize == 8 ? 24 : 20);
        while (cursor + header <= static_cast<int>(bytes.size()))
        {
            char code[4];
            std::memcpy(code, bytes.data() + cursor, 4);
            int blockSize = large ? 0 : readI32(cursor + 4);
            if (!error.empty())
            {
                return false;
            }
            Block block;
            if (large)
            {
                const std::uint64_t longSize = readU64(cursor + 16);
                const std::uint64_t longCount = readU64(cursor + 24);
                if (longSize > 0x7fffffffu || longCount > 0x7fffffffu)
                {
                    error = "A block of this .blend is larger than the reader takes";
                    return false;
                }
                blockSize = static_cast<int>(longSize);
                block.sdna = readI32(cursor + 4);
                block.address = readU64(cursor + 8);
                block.count = static_cast<int>(longCount);
                block.data = cursor + 32;
            }
            else if (pointerSize == 8)
            {
                block.address = readU64(cursor + 8);
                block.sdna = readI32(cursor + 16);
                block.count = readI32(cursor + 20);
                block.data = cursor + 24;
            }
            else
            {
                block.address = readU32(cursor + 8);
                block.sdna = readI32(cursor + 12);
                block.count = readI32(cursor + 16);
                block.data = cursor + 20;
            }
            if (std::memcmp(code, "ENDB", 4) == 0)
            {
                break;
            }
            if (blockSize < 0 || block.data < 0 ||
                static_cast<std::size_t>(block.data) + static_cast<std::size_t>(blockSize) > bytes.size())
            {
                error = "Unexpected end of .blend";
                return false;
            }
            block.size = blockSize;
            blocks.push_back(block);
            cursor = block.data + blockSize;
        }
        int dna = -1;
        int dnaSize = 0;
        for (const Block& block : blocks)
        {
            if (block.size >= 8 && std::memcmp(bytes.data() + block.data, "SDNA", 4) == 0)
            {
                dna = block.data;
                dnaSize = block.size;
                break;
            }
        }
        if (dna < 0 || !parseDna(dna, dnaSize) || !checkLayouts())
        {
            return false;
        }
        if (large)
        {
            // The blocks and the structure table of these files read (checked on a file of
            // 5.2), but what is in them is not what the rest of this reader looks for: a
            // mesh keeps its points, corners and UVs as named attributes and not as MVert,
            // MLoop and MPoly, an object does not save its world matrix, and an action
            // keeps its curves in layers and slots. Such a file is refused with a message.
            const int major = (bytes[13] - '0') * 10 + (bytes[14] - '0');
            const int minor = (bytes[15] - '0') * 10 + (bytes[16] - '0');
            error = "This .blend was saved by Blender " + std::to_string(major) + "." + std::to_string(minor) +
                    ", whose meshes and actions this reader does not know yet. Export it from Blender as glTF (.glb) or FBX and import that.";
            return false;
        }
        for (int i = 0; i < static_cast<int>(blocks.size()); ++i)
        {
            const Block& block = blocks[static_cast<std::size_t>(i)];
            if (block.address == 0 || block.size <= 0)
            {
                continue;
            }
            Range range;
            range.address = block.address;
            range.end = block.address + static_cast<std::uint64_t>(block.size);
            range.data = block.data;
            range.block = i;
            ranges.push_back(range);
        }
        std::sort(ranges.begin(), ranges.end(), [](const Range& a, const Range& b) { return a.address < b.address; });
        return error.empty();
    }

    bool parseDna(int start, int size)
    {
        int p = start;
        auto mark = [&](int at) {
            if (!need(at, 4))
            {
                return std::string{};
            }
            return std::string(reinterpret_cast<const char*>(bytes.data() + at), 4);
        };
        if (mark(p) != "SDNA" || mark(p + 4) != "NAME")
        {
            error = "This Blender file's structure layout was not recognized";
            return false;
        }
        p += 8;
        const int nameCount = readI32(p);
        p += 4;
        if (nameCount <= 0 || nameCount > 100000)
        {
            error = "This Blender file's structure layout was not recognized";
            return false;
        }
        names.reserve(static_cast<std::size_t>(nameCount));
        for (int i = 0; i < nameCount; ++i)
        {
            if (!need(p, 1))
            {
                return false;
            }
            int end = p;
            while (static_cast<std::size_t>(end) < bytes.size() && bytes[static_cast<std::size_t>(end)] != 0)
            {
                ++end;
            }
            names.emplace_back(reinterpret_cast<const char*>(bytes.data() + p), static_cast<std::size_t>(end - p));
            p = end + 1;
        }
        p = start + ((p - start + 3) & ~3);
        p += 4;
        const int typeCount = readI32(p);
        p += 4;
        if (typeCount <= 0 || typeCount > 100000)
        {
            error = "This Blender file's structure layout was not recognized";
            return false;
        }
        for (int i = 0; i < typeCount; ++i)
        {
            if (!need(p, 1))
            {
                return false;
            }
            int end = p;
            while (static_cast<std::size_t>(end) < bytes.size() && bytes[static_cast<std::size_t>(end)] != 0)
            {
                ++end;
            }
            types.emplace_back(reinterpret_cast<const char*>(bytes.data() + p), static_cast<std::size_t>(end - p));
            p = end + 1;
        }
        p = start + ((p - start + 3) & ~3);
        p += 4;
        typeLengths.assign(static_cast<std::size_t>(typeCount), 0);
        for (int i = 0; i < typeCount; ++i)
        {
            typeLengths[static_cast<std::size_t>(i)] = readI16(p) & 0xffff;
            p += 2;
        }
        p = start + ((p - start + 3) & ~3);
        p += 4;
        const int structCount = readI32(p);
        p += 4;
        if (structCount <= 0 || structCount > 100000 || p > start + size)
        {
            error = "This Blender file's structure layout was not recognized";
            return false;
        }
        structs.reserve(static_cast<std::size_t>(structCount));
        for (int i = 0; i < structCount; ++i)
        {
            DnaStruct item;
            item.type = readI16(p);
            const int fieldCount = readI16(p + 2);
            p += 4;
            if (item.type < 0 || item.type >= typeCount || fieldCount < 0 || fieldCount > 10000)
            {
                error = "This Blender file's structure layout was not recognized";
                return false;
            }
            item.fields.resize(static_cast<std::size_t>(fieldCount));
            for (int f = 0; f < fieldCount; ++f)
            {
                item.fields[static_cast<std::size_t>(f)].type = readI16(p);
                item.fields[static_cast<std::size_t>(f)].name = readI16(p + 2);
                p += 4;
            }
            structOf[types[static_cast<std::size_t>(item.type)]] = i;
            structs.push_back(std::move(item));
        }
        (void)size;
        return error.empty();
    }

    int alignOfType(int typeIndex, std::vector<int>& stack)
    {
        if (typeIndex < 0 || typeIndex >= static_cast<int>(types.size()))
        {
            return pointerSize;
        }
        if (typeAlign[static_cast<std::size_t>(typeIndex)] >= 0)
        {
            return typeAlign[static_cast<std::size_t>(typeIndex)];
        }
        const std::string& name = types[static_cast<std::size_t>(typeIndex)];
        const int primitive = primitiveAlign(name);
        if (primitive > 0)
        {
            return primitive;
        }
        if (std::find(stack.begin(), stack.end(), typeIndex) != stack.end())
        {
            return pointerSize;
        }
        stack.push_back(typeIndex);
        int best = 1;
        for (const DnaStruct& item : structs)
        {
            if (item.type != typeIndex)
            {
                continue;
            }
            for (const DnaField& field : item.fields)
            {
                if (field.name < 0 || field.name >= static_cast<int>(names.size()))
                {
                    continue;
                }
                const std::string& fieldName = names[static_cast<std::size_t>(field.name)];
                const int align = fieldName.find('*') != std::string::npos ? pointerSize : alignOfType(field.type, stack);
                best = std::max(best, align);
            }
            break;
        }
        stack.pop_back();
        typeAlign[static_cast<std::size_t>(typeIndex)] = best;
        return best;
    }

    static int primitiveAlign(const std::string& name)
    {
        if (name == "char" || name == "uchar" || name == "byte" || name == "int8_t" || name == "uint8_t")
        {
            return 1;
        }
        if (name == "short" || name == "ushort" || name == "int16_t" || name == "uint16_t")
        {
            return 2;
        }
        if (name == "int" || name == "uint" || name == "int32_t" || name == "uint32_t" || name == "float")
        {
            return 4;
        }
        if (name == "double" || name == "int64_t" || name == "uint64_t")
        {
            return 8;
        }
        return 0;
    }

    bool checkLayouts()
    {
        typeAlign.assign(types.size(), -1);
        for (int si = 0; si < static_cast<int>(structs.size()); ++si)
        {
            int end = 0;
            std::unordered_map<std::string, Field> laid;
            if (!layout(si, end, laid))
            {
                return false;
            }
            const int official = typeLengths[static_cast<std::size_t>(structs[static_cast<std::size_t>(si)].type)];
            if (end != official)
            {
                error = "This Blender file's structure layout was not recognized (" +
                        types[static_cast<std::size_t>(structs[static_cast<std::size_t>(si)].type)] + ")";
                return false;
            }
        }
        return true;
    }

    bool layout(int structIndex, int& end, std::unordered_map<std::string, Field>& out)
    {
        if (structIndex < 0 || structIndex >= static_cast<int>(structs.size()))
        {
            error = "This Blender file's structure layout was not recognized";
            return false;
        }
        const DnaStruct& item = structs[static_cast<std::size_t>(structIndex)];
        int offset = 0;
        std::vector<int> stack;
        for (const DnaField& field : item.fields)
        {
            if (field.name < 0 || field.name >= static_cast<int>(names.size()) || field.type < 0 ||
                field.type >= static_cast<int>(typeLengths.size()))
            {
                error = "This Blender file's structure layout was not recognized";
                return false;
            }
            const std::string& dnaName = names[static_cast<std::size_t>(field.name)];
            const bool pointer = dnaName.find('*') != std::string::npos;
            const int align = pointer ? pointerSize : alignOfType(field.type, stack);
            if (align <= 0 || (align & (align - 1)) != 0)
            {
                error = "This Blender file's structure layout was not recognized";
                return false;
            }
            offset = (offset + align - 1) & ~(align - 1);
            const int element = pointer ? pointerSize : typeLengths[static_cast<std::size_t>(field.type)];
            const int size = element * arrayProduct(dnaName);
            Field stored;
            stored.offset = offset;
            stored.size = size;
            stored.pointer = pointer;
            stored.ok = true;
            const std::string key = baseName(dnaName);
            if (!key.empty() && out.find(key) == out.end())
            {
                out.emplace(key, stored);
            }
            offset += size;
        }
        stack.clear();
        const int align = std::max(1, alignOfType(item.type, stack));
        end = (offset + align - 1) & ~(align - 1);
        return true;
    }

    const std::unordered_map<std::string, Field>& fieldsOf(const std::string& name)
    {
        const auto found = fieldCache.find(name);
        if (found != fieldCache.end())
        {
            return found->second;
        }
        std::unordered_map<std::string, Field> laid;
        const auto index = structOf.find(name);
        if (index == structOf.end())
        {
            if (error.empty())
            {
                error = "This Blender file is missing " + name;
            }
            fieldCache.emplace(name, laid);
            return fieldCache.find(name)->second;
        }
        int end = 0;
        layout(index->second, end, laid);
        fieldCache.emplace(name, std::move(laid));
        return fieldCache.find(name)->second;
    }

    Field field(const std::string& structName, const std::string& name)
    {
        const auto& table = fieldsOf(structName);
        const auto found = table.find(name);
        if (found == table.end())
        {
            return {};
        }
        return found->second;
    }

    Field requireField(const std::string& structName, const std::string& name)
    {
        Field found = field(structName, name);
        if (!found.ok && error.empty())
        {
            error = "This Blender file is missing " + structName + "." + name;
        }
        return found;
    }

    int structLength(const std::string& name)
    {
        const auto index = structOf.find(name);
        if (index == structOf.end())
        {
            if (error.empty())
            {
                error = "This Blender file is missing " + name;
            }
            return 0;
        }
        return typeLengths[static_cast<std::size_t>(structs[static_cast<std::size_t>(index->second)].type)];
    }

    std::string structName(int sdna) const
    {
        if (sdna < 0 || sdna >= static_cast<int>(structs.size()))
        {
            return {};
        }
        const int type = structs[static_cast<std::size_t>(sdna)].type;
        if (type < 0 || type >= static_cast<int>(types.size()))
        {
            return {};
        }
        return types[static_cast<std::size_t>(type)];
    }

    int readInt(int base, const Field& item)
    {
        if (!item.ok || item.pointer)
        {
            return 0;
        }
        if (item.size >= 4)
        {
            return readI32(base + item.offset);
        }
        if (item.size == 2)
        {
            return readI16(base + item.offset);
        }
        if (item.size == 1 && need(base + item.offset, 1))
        {
            return static_cast<signed char>(bytes[static_cast<std::size_t>(base + item.offset)]);
        }
        return 0;
    }

    float readFloat(int base, const Field& item)
    {
        if (!item.ok || item.size < 4)
        {
            return 0.f;
        }
        return readF32(base + item.offset);
    }

    std::uint64_t readPointer(int base, const Field& item)
    {
        if (!item.ok)
        {
            return 0;
        }
        return readPtr(base + item.offset);
    }

    mh::Matrix4 readMatrix(int base, const Field& item)
    {
        mh::Matrix4 matrix = mh::Matrix4::identity();
        if (!item.ok || item.size < 64)
        {
            return matrix;
        }
        for (int i = 0; i < 16; ++i)
        {
            matrix.m[i] = readF32(base + item.offset + i * 4);
        }
        return matrix;
    }

    std::string readInline(int base, const Field& item)
    {
        if (!item.ok || item.pointer || item.size <= 0)
        {
            return {};
        }
        return readChars(base + item.offset, item.size);
    }

    std::uint64_t listFirst(int base, const std::string& structName, const char* listName)
    {
        const Field list = field(structName, listName);
        const Field first = field("ListBase", "first");
        if (!list.ok || !first.ok)
        {
            return 0;
        }
        return readPtr(base + list.offset + first.offset);
    }
};

constexpr int kBoneConnected = 1 << 4;
constexpr int kBoneHinge = 1 << 9;
constexpr int kConstraintDisable = 1 << 2;
constexpr int kConstraintOff = 1 << 9;
constexpr int kMirrorAxisX = 1 << 3;
constexpr int kMirrorAxisY = 1 << 4;
constexpr int kMirrorAxisZ = 1 << 5;
constexpr int kMirrorVGroup = 1 << 6;
constexpr int kMirrorNoMerge = 1 << 7;

struct Mirror
{
    bool on = false;
    int axis = 0;
    bool groups = false;
    bool noMerge = false;
    float tolerance = 0.001f;
    bool afterArmature = false;
};

struct MeshPart
{
    int offset = 0;
    mh::Matrix4 object = mh::Matrix4::identity();
    Mirror mirror;
};

float evalCurve(const std::vector<CurveKey>& keys, float frame)
{
    if (keys.empty())
    {
        return 0.f;
    }
    if (frame <= keys.front().frame)
    {
        return keys.front().value;
    }
    if (frame >= keys.back().frame)
    {
        return keys.back().value;
    }
    std::size_t index = 0;
    while (index + 1 < keys.size() && keys[index + 1].frame <= frame)
    {
        ++index;
    }
    if (index + 1 >= keys.size())
    {
        return keys.back().value;
    }
    const CurveKey& left = keys[index];
    const CurveKey& right = keys[index + 1];
    if (std::fabs(frame - left.frame) <= 1.0e-4f)
    {
        return left.value;
    }
    const float span = right.frame - left.frame;
    if (span <= 1.0e-5f || left.ipo == 0)
    {
        return left.value;
    }
    if (left.ipo == 1)
    {
        const float u = (frame - left.frame) / span;
        return left.value + (right.value - left.value) * u;
    }
    float x1 = left.rightX;
    float x2 = right.leftX;
    if (x1 < left.frame)
    {
        x1 = left.frame;
    }
    if (x1 > right.frame)
    {
        x1 = right.frame;
    }
    if (x2 < left.frame)
    {
        x2 = left.frame;
    }
    if (x2 > right.frame)
    {
        x2 = right.frame;
    }
    float lo = 0.f;
    float hi = 1.f;
    for (int step = 0; step < 24; ++step)
    {
        const float t = (lo + hi) * 0.5f;
        const float u = 1.f - t;
        const float x = u * u * u * left.frame + 3.f * u * u * t * x1 + 3.f * u * t * t * x2 + t * t * t * right.frame;
        if (x < frame)
        {
            lo = t;
        }
        else
        {
            hi = t;
        }
    }
    const float t = (lo + hi) * 0.5f;
    const float u = 1.f - t;
    return u * u * u * left.value + 3.f * u * u * t * left.rightY + 3.f * u * t * t * right.leftY + t * t * t * right.value;
}

mh::Matrix4 channelMatrix(const mh::vector3& location, float w, float x, float y, float z, const mh::vector3& scale, bool connected)
{
    mh::Matrix4 matrix = quatToMat(w, x, y, z);
    matrix.m[0] *= scale.x;
    matrix.m[1] *= scale.x;
    matrix.m[2] *= scale.x;
    matrix.m[4] *= scale.y;
    matrix.m[5] *= scale.y;
    matrix.m[6] *= scale.y;
    matrix.m[8] *= scale.z;
    matrix.m[9] *= scale.z;
    matrix.m[10] *= scale.z;
    if (!connected)
    {
        matrix.m[12] = location.x;
        matrix.m[13] = location.y;
        matrix.m[14] = location.z;
    }
    return matrix;
}

mh::vector3 translationOf(const mh::Matrix4& matrix)
{
    return {matrix.m[12], matrix.m[13], matrix.m[14]};
}

mh::vector3 tailOf(const mh::Matrix4& pose, float length)
{
    const mh::vector3 axis{pose.m[4], pose.m[5], pose.m[6]};
    return translationOf(pose) + axis * length;
}

void replaceRotation(mh::Matrix4& matrix, const mh::Matrix4& rotation)
{
    mh::vector3 position;
    mh::quaternion ignored;
    mh::vector3 scale;
    decomposeBind(matrix, position, ignored, scale);
    matrix = mh::Matrix4::translation(position) * rotation * mh::Matrix4::scale(scale);
}

struct BakedRig
{
    std::vector<Bone> bones;
    std::vector<mh::Matrix4> rest;
    std::vector<std::vector<int>> children;
    std::vector<std::vector<const Curve*>> location;
    std::vector<std::vector<const Curve*>> rotation;
    std::vector<std::vector<const Curve*>> scale;
    std::vector<std::string> paths;
    mh::Matrix4 armature = mh::Matrix4::identity();
    mutable bool warnedOrder = false;
    std::string* warning = nullptr;

    mh::Matrix4 spaceOf(int bone, const std::vector<mh::Matrix4>& pose, int space) const
    {
        const mh::Matrix4& current = pose[static_cast<std::size_t>(bone)];
        if (space == 0)
        {
            return armature * current;
        }
        if (space == 2)
        {
            return current;
        }
        if (space == 3)
        {
            return bones[static_cast<std::size_t>(bone)].arm.inverse() * current;
        }
        const int parent = bones[static_cast<std::size_t>(bone)].parent;
        const mh::Matrix4 parentPose = parent >= 0 ? pose[static_cast<std::size_t>(parent)] : mh::Matrix4::identity();
        return rest[static_cast<std::size_t>(bone)].inverse() * parentPose.inverse() * current;
    }

    mh::Matrix4 poseOf(int bone, const mh::Matrix4& space, const std::vector<mh::Matrix4>& pose, int which) const
    {
        if (which == 0)
        {
            return armature.inverse() * space;
        }
        if (which == 2)
        {
            return space;
        }
        if (which == 3)
        {
            return bones[static_cast<std::size_t>(bone)].arm * space;
        }
        const int parent = bones[static_cast<std::size_t>(bone)].parent;
        const mh::Matrix4 parentPose = parent >= 0 ? pose[static_cast<std::size_t>(parent)] : mh::Matrix4::identity();
        return parentPose * rest[static_cast<std::size_t>(bone)] * space;
    }

    void transformSubtree(std::vector<mh::Matrix4>& pose, int bone, const mh::Matrix4& delta, int depth) const
    {
        if (depth > 64 || bone < 0)
        {
            return;
        }
        pose[static_cast<std::size_t>(bone)] = delta * pose[static_cast<std::size_t>(bone)];
        for (int child : children[static_cast<std::size_t>(bone)])
        {
            transformSubtree(pose, child, delta, depth + 1);
        }
    }

    void solveIk(std::vector<mh::Matrix4>& pose, const std::vector<mh::vector3>& heads) const
    {
        for (int tip = 0; tip < static_cast<int>(bones.size()); ++tip)
        {
            for (const Constraint& constraint : bones[static_cast<std::size_t>(tip)].constraints)
            {
                if (constraint.type != 3 || (constraint.flag & (kConstraintDisable | kConstraintOff)) != 0)
                {
                    continue;
                }
                int target = -1;
                int pole = -1;
                for (int b = 0; b < static_cast<int>(bones.size()); ++b)
                {
                    if (bones[static_cast<std::size_t>(b)].name == constraint.subtarget)
                    {
                        target = b;
                    }
                    if (!constraint.poleSubtarget.empty() && bones[static_cast<std::size_t>(b)].name == constraint.poleSubtarget)
                    {
                        pole = b;
                    }
                }
                if (target < 0)
                {
                    continue;
                }
                std::vector<int> chain;
                int cursor = tip;
                const int limit = constraint.rootBone > 0 ? constraint.rootBone : static_cast<int>(bones.size());
                for (int step = 0; step < limit && cursor >= 0; ++step)
                {
                    chain.push_back(cursor);
                    cursor = bones[static_cast<std::size_t>(cursor)].parent;
                }
                if (chain.empty())
                {
                    continue;
                }
                const int root = chain.back();
                const mh::vector3 goal = heads[static_cast<std::size_t>(target)];
                const int iterations = std::max(1, std::min(constraint.iterations, 64));
                auto endPoint = [&]() {
                    return constraint.useTail ? tailOf(pose[static_cast<std::size_t>(tip)], bones[static_cast<std::size_t>(tip)].length) :
                                                translationOf(pose[static_cast<std::size_t>(tip)]);
                };
                for (int iter = 0; iter < iterations; ++iter)
                {
                    if ((endPoint() - goal).length() < 1.0e-4f)
                    {
                        break;
                    }
                    for (int bone : chain)
                    {
                        const mh::vector3 pivot = translationOf(pose[static_cast<std::size_t>(bone)]);
                        const mh::vector3 current = endPoint() - pivot;
                        const mh::vector3 desired = goal - pivot;
                        if (current.lengthSquared() < 1.0e-12f || desired.lengthSquared() < 1.0e-12f)
                        {
                            continue;
                        }
                        const mh::vector3 currentN = current.normalized();
                        const mh::vector3 desiredN = desired.normalized();
                        mh::vector3 axis = mh::cross(currentN, desiredN);
                        const float sine = axis.length();
                        const float cosine = mh::dot(currentN, desiredN);
                        float degrees = 0.f;
                        if (sine < 1.0e-8f)
                        {
                            if (cosine > 0.f)
                            {
                                continue;
                            }
                            axis = mh::cross(currentN, mh::vector3{1.f, 0.f, 0.f});
                            if (axis.lengthSquared() < 1.0e-12f)
                            {
                                axis = mh::cross(currentN, mh::vector3{0.f, 1.f, 0.f});
                            }
                            axis = axis.normalized();
                            degrees = 180.f;
                        }
                        else
                        {
                            axis = axis * (1.f / sine);
                            degrees = std::atan2(sine, cosine) * (180.f / 3.14159265f);
                        }
                        const mh::Matrix4 spin = mh::Matrix4::rotation(mh::quaternion::fromAxisAngle(axis, degrees));
                        const mh::Matrix4 delta =
                            mh::Matrix4::translation(pivot) * spin * mh::Matrix4::translation(-pivot);
                        transformSubtree(pose, bone, delta, 0);
                    }
                    if (pole >= 0 && chain.size() >= 2)
                    {
                        const mh::vector3 rootHead = translationOf(pose[static_cast<std::size_t>(root)]);
                        mh::vector3 axis = goal - rootHead;
                        if (axis.lengthSquared() > 1.0e-12f)
                        {
                            axis = axis.normalized();
                            const int joint = chain[1];
                            mh::vector3 jointV = translationOf(pose[static_cast<std::size_t>(joint)]) - rootHead;
                            mh::vector3 poleV = heads[static_cast<std::size_t>(pole)] - rootHead;
                            jointV -= axis * mh::dot(jointV, axis);
                            poleV -= axis * mh::dot(poleV, axis);
                            if (jointV.lengthSquared() > 1.0e-12f && poleV.lengthSquared() > 1.0e-12f)
                            {
                                jointV = jointV.normalized();
                                poleV = poleV.normalized();
                                const float signedAngle = std::atan2(mh::dot(axis, mh::cross(jointV, poleV)), mh::dot(jointV, poleV));
                                const float degrees = (signedAngle + constraint.poleAngle) * (180.f / 3.14159265f);
                                const mh::Matrix4 spin = mh::Matrix4::rotation(mh::quaternion::fromAxisAngle(axis, degrees));
                                const mh::Matrix4 delta =
                                    mh::Matrix4::translation(rootHead) * spin * mh::Matrix4::translation(-rootHead);
                                transformSubtree(pose, root, delta, 0);
                            }
                        }
                    }
                }
            }
        }
    }

    void solveCopy(std::vector<mh::Matrix4>& pose) const
    {
        struct Item
        {
            int bone = 0;
            int constraint = 0;
            int depth = 0;
            int order = 0;
        };
        std::vector<Item> items;
        std::vector<int> depth(bones.size(), 0);
        for (int i = 0; i < static_cast<int>(bones.size()); ++i)
        {
            const int parent = bones[static_cast<std::size_t>(i)].parent;
            depth[static_cast<std::size_t>(i)] = parent >= 0 ? depth[static_cast<std::size_t>(parent)] + 1 : 0;
        }
        int order = 0;
        for (int i = 0; i < static_cast<int>(bones.size()); ++i)
        {
            const std::vector<Constraint>& list = bones[static_cast<std::size_t>(i)].constraints;
            for (int c = 0; c < static_cast<int>(list.size()); ++c)
            {
                if (list[static_cast<std::size_t>(c)].type == 8)
                {
                    items.push_back({i, c, depth[static_cast<std::size_t>(i)], order++});
                }
            }
        }
        std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            if (a.depth != b.depth)
            {
                return a.depth > b.depth;
            }
            return a.order < b.order;
        });
        for (const Item& item : items)
        {
            const Constraint& constraint = bones[static_cast<std::size_t>(item.bone)].constraints[static_cast<std::size_t>(item.constraint)];
            if ((constraint.flag & (kConstraintDisable | kConstraintOff)) != 0 || constraint.enforce <= 0.f)
            {
                continue;
            }
            int target = -1;
            for (int b = 0; b < static_cast<int>(bones.size()); ++b)
            {
                if (bones[static_cast<std::size_t>(b)].name == constraint.subtarget)
                {
                    target = b;
                    break;
                }
            }
            if (target < 0 || target == item.bone)
            {
                continue;
            }
            if (constraint.eulerOrder > 1 && !warnedOrder)
            {
                warnedOrder = true;
                if (warning)
                {
                    note(*warning, "A copy-rotation uses an euler order other than XYZ.");
                }
            }
            const int ownSpace = constraint.ownSpace >= 0 && constraint.ownSpace <= 3 ? constraint.ownSpace : 1;
            const int targetSpace = constraint.targetSpace >= 0 && constraint.targetSpace <= 3 ? constraint.targetSpace : 1;
            mh::Matrix4 owner = spaceOf(item.bone, pose, ownSpace);
            const mh::Matrix4 source = spaceOf(target, pose, targetSpace);
            const mh::Matrix4 ownerRot = normalized3(owner);
            const mh::Matrix4 sourceRot = normalized3(source);
            float ownerEul[3];
            float eul[3];
            matToEul(ownerRot, ownerEul);
            matToCompatibleEul(sourceRot, ownerEul, eul);
            float fallback[3] = {ownerEul[0], ownerEul[1], ownerEul[2]};
            if (constraint.mix != 0 && constraint.mix != 1)
            {
                fallback[0] = fallback[1] = fallback[2] = 0.f;
            }
            const int bits[3] = {1, 2, 4};
            const int invert[3] = {16, 32, 64};
            for (int axis = 0; axis < 3; ++axis)
            {
                if ((constraint.rotFlag & bits[axis]) == 0)
                {
                    eul[axis] = fallback[axis];
                    continue;
                }
                if (constraint.mix == 1)
                {
                    rotateEul(eul, axis, ownerEul[axis]);
                }
                if ((constraint.rotFlag & invert[axis]) != 0)
                {
                    eul[axis] = -eul[axis];
                }
            }
            if (constraint.mix == 2)
            {
                eul[0] += ownerEul[0];
                eul[1] += ownerEul[1];
                eul[2] += ownerEul[2];
            }
            if (constraint.enforce < 0.999f)
            {
                for (int axis = 0; axis < 3; ++axis)
                {
                    eul[axis] = ownerEul[axis] + (eul[axis] - ownerEul[axis]) * constraint.enforce;
                }
            }
            compatibleEul(eul, ownerEul);
            mh::Matrix4 spin = eulToMat(eul[0], eul[1], eul[2]);
            if (constraint.mix == 3)
            {
                spin = spin * ownerRot;
            }
            else if (constraint.mix == 4)
            {
                spin = ownerRot * spin;
            }
            replaceRotation(owner, spin);
            const mh::Matrix4 oldPose = pose[static_cast<std::size_t>(item.bone)];
            const mh::Matrix4 newPose = poseOf(item.bone, owner, pose, ownSpace);
            pose[static_cast<std::size_t>(item.bone)] = newPose;
            const mh::Matrix4 delta = newPose * oldPose.inverse();
            for (int child : children[static_cast<std::size_t>(item.bone)])
            {
                transformSubtree(pose, child, delta, 0);
            }
        }
    }

    std::vector<mh::Matrix4> poseAt(const Action& action, float frame) const
    {
        const int count = static_cast<int>(bones.size());
        std::vector<mh::Matrix4> pose(static_cast<std::size_t>(count), mh::Matrix4::identity());
        for (int i = 0; i < count; ++i)
        {
            mh::vector3 sampledLocation{};
            mh::vector3 sampledScale{1.f, 1.f, 1.f};
            float quat[4] = {1.f, 0.f, 0.f, 0.f};
            bool useQuat = false;
            for (const Curve* curve : rotation[static_cast<std::size_t>(i)])
            {
                if (curve && curve->index >= 0 && curve->index < 4)
                {
                    quat[curve->index] = evalCurve(curve->keys, frame);
                    useQuat = true;
                }
            }
            if (!useQuat)
            {
                float euler[3] = {};
                bool useEuler = false;
                for (const Curve* curve : rotation[static_cast<std::size_t>(i)])
                {
                    (void)curve;
                }
                for (const Curve& curve : action.curves)
                {
                    if (curve.bone == i && curve.property == 3 && curve.index >= 0 && curve.index < 3)
                    {
                        euler[curve.index] = evalCurve(curve.keys, frame);
                        useEuler = true;
                    }
                }
                if (useEuler)
                {
                    const mh::Matrix4 matrix = eulToMat(euler[0], euler[1], euler[2]);
                    mh::vector3 ignored;
                    mh::quaternion rotationQ;
                    mh::vector3 ignoredScale;
                    decomposeBind(matrix, ignored, rotationQ, ignoredScale);
                    quat[0] = rotationQ.w;
                    quat[1] = rotationQ.x;
                    quat[2] = rotationQ.y;
                    quat[3] = rotationQ.z;
                }
            }
            for (const Curve* curve : location[static_cast<std::size_t>(i)])
            {
                if (!curve || curve->index < 0 || curve->index > 2)
                {
                    continue;
                }
                const float value = evalCurve(curve->keys, frame);
                if (curve->index == 0)
                {
                    sampledLocation.x = value;
                }
                else if (curve->index == 1)
                {
                    sampledLocation.y = value;
                }
                else
                {
                    sampledLocation.z = value;
                }
            }
            for (const Curve* curve : scale[static_cast<std::size_t>(i)])
            {
                if (!curve || curve->index < 0 || curve->index > 2)
                {
                    continue;
                }
                const float value = evalCurve(curve->keys, frame);
                if (curve->index == 0)
                {
                    sampledScale.x = value;
                }
                else if (curve->index == 1)
                {
                    sampledScale.y = value;
                }
                else
                {
                    sampledScale.z = value;
                }
            }
            const bool connected = (bones[static_cast<std::size_t>(i)].flag & kBoneConnected) != 0;
            const mh::Matrix4 chan =
                channelMatrix(sampledLocation, quat[0], quat[1], quat[2], quat[3], sampledScale, connected);
            const int parent = bones[static_cast<std::size_t>(i)].parent;
            const mh::Matrix4 parentPose = parent >= 0 ? pose[static_cast<std::size_t>(parent)] : mh::Matrix4::identity();
            pose[static_cast<std::size_t>(i)] =
                (parent >= 0 ? parentPose * rest[static_cast<std::size_t>(i)] : rest[static_cast<std::size_t>(i)]) * chan;
        }
        if (constraintSolve())
        {
            std::vector<mh::vector3> heads(static_cast<std::size_t>(count));
            for (int i = 0; i < count; ++i)
            {
                heads[static_cast<std::size_t>(i)] = translationOf(pose[static_cast<std::size_t>(i)]);
            }
            solveIk(pose, heads);
            solveCopy(pose);
        }
        return pose;
    }
};

void fan(std::vector<std::uint32_t>& indices, const std::vector<std::uint32_t>& corners)
{
    if (corners.size() < 3)
    {
        return;
    }
    for (std::size_t i = 1; i + 1 < corners.size(); ++i)
    {
        indices.push_back(corners[0]);
        indices.push_back(corners[i]);
        indices.push_back(corners[i + 1]);
    }
}

void keepTopWeights(int bones[4], float weights[4], const std::vector<std::pair<int, float>>& influences)
{
    for (int i = 0; i < 4; ++i)
    {
        bones[i] = -1;
        weights[i] = 0.f;
    }
    std::vector<std::pair<int, float>> ranked = influences;
    std::sort(ranked.begin(), ranked.end(), [](const std::pair<int, float>& a, const std::pair<int, float>& b) {
        return a.second > b.second;
    });
    float sum = 0.f;
    const int n = std::min(4, static_cast<int>(ranked.size()));
    for (int i = 0; i < n; ++i)
    {
        if (ranked[static_cast<std::size_t>(i)].first < 0 || ranked[static_cast<std::size_t>(i)].second <= 0.f)
        {
            continue;
        }
        bones[i] = ranked[static_cast<std::size_t>(i)].first;
        weights[i] = ranked[static_cast<std::size_t>(i)].second;
        sum += weights[i];
    }
    if (sum > 1.0e-8f)
    {
        for (int i = 0; i < 4; ++i)
        {
            weights[i] /= sum;
        }
    }
}

struct BlendPiece
{
    std::string name;
    std::uint64_t address = 0;
    std::uint64_t parent = 0;
    std::uint32_t cornerBegin = 0;
    std::uint32_t cornerCount = 0;
    std::uint32_t indexBegin = 0;
    std::uint32_t indexCount = 0;
};

// Vertices are already in armature space, so each piece keeps an identity
// transform. A real local matrix would apply the pose twice.
bool writeBlendPieces(
    const ModelImportRequest& request,
    const std::vector<mh::Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const mh::MeshSkin& skin,
    const std::vector<BlendPiece>& pieces,
    std::filesystem::path& firstMesh,
    ModelImportResult& result)
{
    std::unordered_map<std::uint64_t, int> addressPiece;
    for (int i = 0; i < static_cast<int>(pieces.size()); ++i)
    {
        if (pieces[static_cast<std::size_t>(i)].address != 0)
        {
            addressPiece.emplace(pieces[static_cast<std::size_t>(i)].address, i);
        }
    }

    std::vector<int> order;
    std::vector<char> ready(pieces.size(), 0);
    bool progressed = true;
    while (progressed)
    {
        progressed = false;
        for (int i = 0; i < static_cast<int>(pieces.size()); ++i)
        {
            if (ready[static_cast<std::size_t>(i)])
            {
                continue;
            }
            const auto owner = addressPiece.find(pieces[static_cast<std::size_t>(i)].parent);
            const bool parentIsPiece = owner != addressPiece.end() && owner->second != i;
            if (parentIsPiece && !ready[static_cast<std::size_t>(owner->second)])
            {
                continue;
            }
            ready[static_cast<std::size_t>(i)] = 1;
            order.push_back(i);
            progressed = true;
        }
    }
    for (int i = 0; i < static_cast<int>(pieces.size()); ++i)
    {
        if (!ready[static_cast<std::size_t>(i)])
        {
            order.push_back(i);
        }
    }

    ImportedPart root;
    root.name = request.meshId;
    root.sourceNode = ".";
    root.parent = -1;
    root.rotation[3] = 1.f;
    root.scale[0] = 1.f;
    root.scale[1] = 1.f;
    root.scale[2] = 1.f;
    result.parts.push_back(root);

    std::unordered_map<int, int> piecePart;
    std::vector<std::filesystem::path> written;
    auto fail = [&]() {
        std::error_code ec;
        for (const std::filesystem::path& path : written)
        {
            std::filesystem::remove(path, ec);
        }
        result.parts.clear();
        result.error = "Could not write cooked mesh";
        result.ok = false;
    };
    auto meshIdTaken = [&](const std::string& id) {
        if (id == request.meshId)
        {
            return true;
        }
        for (const ImportedPart& part : result.parts)
        {
            if (part.meshId == id)
            {
                return true;
            }
        }
        return false;
    };
    auto uniqueName = [&](int parent, const std::string& base) {
        auto taken = [&](const std::string& candidate) {
            for (const ImportedPart& part : result.parts)
            {
                if (part.parent == parent && part.name == candidate)
                {
                    return true;
                }
            }
            return false;
        };
        if (!taken(base))
        {
            return base;
        }
        for (int n = 2; n < 10000; ++n)
        {
            const std::string candidate = base + "_" + std::to_string(n);
            if (!taken(candidate))
            {
                return candidate;
            }
        }
        return base + "_x";
    };

    int writtenCount = 0;
    for (int index : order)
    {
        const BlendPiece& piece = pieces[static_cast<std::size_t>(index)];
        const std::size_t vertEnd = static_cast<std::size_t>(piece.cornerBegin) + piece.cornerCount;
        const std::size_t indexEnd = static_cast<std::size_t>(piece.indexBegin) + piece.indexCount;
        if (piece.cornerCount == 0 || piece.indexCount == 0 || vertEnd > vertices.size() || indexEnd > indices.size())
        {
            continue;
        }

        std::vector<mh::Vertex> partVerts(
            vertices.begin() + static_cast<std::ptrdiff_t>(piece.cornerBegin),
            vertices.begin() + static_cast<std::ptrdiff_t>(vertEnd));
        std::vector<std::uint32_t> partIndices;
        partIndices.reserve(piece.indexCount);
        const std::uint32_t vertLimit = piece.cornerBegin + piece.cornerCount;
        for (std::uint32_t i = piece.indexBegin; i + 2 < piece.indexBegin + piece.indexCount; i += 3)
        {
            const std::uint32_t a = indices[i];
            const std::uint32_t b = indices[i + 1];
            const std::uint32_t c = indices[i + 2];
            if (a < piece.cornerBegin || b < piece.cornerBegin || c < piece.cornerBegin || a >= vertLimit ||
                b >= vertLimit || c >= vertLimit)
            {
                continue;
            }
            partIndices.push_back(a - piece.cornerBegin);
            partIndices.push_back(b - piece.cornerBegin);
            partIndices.push_back(c - piece.cornerBegin);
        }
        if (partVerts.empty() || partIndices.empty())
        {
            continue;
        }

        mh::MeshSkin partSkin;
        partSkin.nodes = skin.nodes;
        partSkin.bindings = skin.bindings;
        partSkin.joints.assign(partVerts.size() * 4, 0xffff);
        partSkin.weights.assign(partVerts.size() * 4, 0.f);
        for (std::uint32_t v = 0; v < piece.cornerCount; ++v)
        {
            const std::size_t from = (static_cast<std::size_t>(piece.cornerBegin) + v) * 4;
            const std::size_t to = static_cast<std::size_t>(v) * 4;
            for (int slot = 0; slot < 4; ++slot)
            {
                if (from + static_cast<std::size_t>(slot) >= skin.joints.size() ||
                    from + static_cast<std::size_t>(slot) >= skin.weights.size())
                {
                    break;
                }
                partSkin.joints[to + static_cast<std::size_t>(slot)] = skin.joints[from + static_cast<std::size_t>(slot)];
                partSkin.weights[to + static_cast<std::size_t>(slot)] = skin.weights[from + static_cast<std::size_t>(slot)];
            }
        }

        int parentPart = 0;
        const auto owner = addressPiece.find(piece.parent);
        if (owner != addressPiece.end())
        {
            const auto placed = piecePart.find(owner->second);
            if (placed != piecePart.end())
            {
                parentPart = placed->second;
            }
        }

        const std::string rawName = piece.name.empty() ? std::string("Mesh") : piece.name;
        const std::string display = sanitizeClip(rawName);
        std::string meshId = request.meshId + "_" + sanitizeClip(rawName);
        if (meshIdTaken(meshId))
        {
            for (int n = 2; n < 10000 && meshIdTaken(meshId); ++n)
            {
                meshId = request.meshId + "_" + sanitizeClip(rawName) + "_" + std::to_string(n);
            }
        }
        const std::filesystem::path meshPath = projectContentDir(request.contentDir) / (meshId + ".mhmesh");
        std::error_code dirEc;
        std::filesystem::create_directories(meshPath.parent_path(), dirEc);
        mh::Mesh mesh;
        mesh.setVertices(std::move(partVerts));
        mesh.setIndices(std::move(partIndices));
        mesh.addSubMesh({"", 0, mesh.indexCount()});
        mesh.setSkin(std::move(partSkin));
        written.push_back(meshPath);
        if (!mesh.hasSkin() || !mh::writeMeshBinary(mesh, meshPath))
        {
            fail();
            return false;
        }

        ImportedPart part;
        part.parent = parentPart;
        part.name = uniqueName(parentPart, display);
        part.sourceNode = rawName;
        part.meshId = meshId;
        part.meshFile = relativeTo(request.contentDir, meshPath);
        part.rotation[3] = 1.f;
        part.scale[0] = 1.f;
        part.scale[1] = 1.f;
        part.scale[2] = 1.f;
        result.parts.push_back(std::move(part));
        piecePart[index] = static_cast<int>(result.parts.size()) - 1;
        if (firstMesh.empty())
        {
            firstMesh = meshPath;
        }
        ++writtenCount;
    }

    if (writtenCount == 0 || firstMesh.empty())
    {
        fail();
        return false;
    }
    result.skinned = true;
    return true;
}

bool cookBlend(BlendDoc& doc, const ModelImportRequest& request, ModelImportResult& result)
{
    const Field idNameField = doc.requireField("ID", "name");
    const Field objectId = doc.requireField("Object", "id");
    const Field objectType = doc.requireField("Object", "type");
    const Field objectData = doc.requireField("Object", "data");
    const Field objectParent = doc.requireField("Object", "parent");
    const Field objectPose = doc.requireField("Object", "pose");
    const Field objectMatrix = doc.requireField("Object", "obmat");
    const Field modifierType = doc.requireField("ModifierData", "type");
    if (!idNameField.ok || !objectId.ok || !objectType.ok || !objectData.ok || !objectParent.ok || !objectPose.ok ||
        !objectMatrix.ok || !modifierType.ok)
    {
        result.error = doc.error.empty() ? "This Blender file is missing Object" : doc.error;
        return false;
    }

    struct ObjectRef
    {
        std::uint64_t address = 0;
        int offset = 0;
        int type = 0;
        std::uint64_t data = 0;
        std::uint64_t parent = 0;
        std::uint64_t pose = 0;
        mh::Matrix4 matrix = mh::Matrix4::identity();
        std::string name;
    };
    std::vector<ObjectRef> objects;
    const int objectLength = doc.structLength("Object");
    for (const BlendDoc::Block& block : doc.blocks)
    {
        if (doc.structName(block.sdna) != "Object" || objectLength <= 0 || block.count <= 0)
        {
            continue;
        }
        for (int i = 0; i < block.count; ++i)
        {
            ObjectRef item;
            item.address = block.address + static_cast<std::uint64_t>(i * objectLength);
            item.offset = block.data + i * objectLength;
            item.type = doc.readInt(item.offset, objectType);
            item.data = doc.readPointer(item.offset, objectData);
            item.parent = doc.readPointer(item.offset, objectParent);
            item.pose = doc.readPointer(item.offset, objectPose);
            item.matrix = doc.readMatrix(item.offset, objectMatrix);
            item.name = idName(doc.readInline(item.offset + objectId.offset, idNameField));
            objects.push_back(std::move(item));
        }
    }

    const ObjectRef* armature = nullptr;
    int bestLinks = -1;
    for (const ObjectRef& candidate : objects)
    {
        if (candidate.type != 25)
        {
            continue;
        }
        int links = 0;
        for (const ObjectRef& item : objects)
        {
            if (item.type == 1 && item.parent == candidate.address)
            {
                ++links;
            }
        }
        if (links > bestLinks)
        {
            bestLinks = links;
            armature = &candidate;
        }
    }
    if (!armature)
    {
        result.error = "No armature in this .blend";
        return false;
    }
    const std::uint64_t armatureAddress = armature->address;
    const mh::Matrix4 armatureMatrix = armature->matrix;
    const mh::Matrix4 inverseArmature = armatureMatrix.inverse();
    const std::uint64_t armatureData = armature->data;
    const std::uint64_t poseAddress = armature->pose;

    int dataOffset = 0;
    int dataSdna = 0;
    int dataAvail = 0;
    if (!doc.locate(armatureData, dataOffset, dataSdna, dataAvail) || doc.structName(dataSdna) != "bArmature")
    {
        result.error = "The armature has no bones";
        return false;
    }
    const Field boneName = doc.requireField("Bone", "name");
    const Field boneParent = doc.requireField("Bone", "parent");
    const Field boneFlag = doc.requireField("Bone", "flag");
    const Field boneMatrix = doc.requireField("Bone", "arm_mat");
    const Field boneLength = doc.requireField("Bone", "length");
    const Field boneInherit = doc.field("Bone", "inherit_scale_mode");
    const Field boneNext = doc.field("Bone", "next");
    if (!boneName.ok || !boneParent.ok || !boneFlag.ok || !boneMatrix.ok || !boneLength.ok)
    {
        result.error = doc.error;
        return false;
    }

    std::vector<Bone> bones;
    std::unordered_map<std::uint64_t, int> boneIndex;
    const int nextOffset = boneNext.ok ? boneNext.offset : 0;
    auto walkBone = [&](auto&& self, std::uint64_t address, int parent) -> void {
        if (address == 0 || boneIndex.count(address) != 0)
        {
            return;
        }
        int offset = 0;
        int sdna = 0;
        int avail = 0;
        if (!doc.locate(address, offset, sdna, avail))
        {
            return;
        }
        const int index = static_cast<int>(bones.size());
        boneIndex.emplace(address, index);
        Bone bone;
        bone.name = doc.readInline(offset, boneName);
        bone.parent = parent;
        bone.flag = doc.readInt(offset, boneFlag);
        bone.inherit = doc.readInt(offset, boneInherit);
        bone.length = doc.readFloat(offset, boneLength);
        bone.arm = doc.readMatrix(offset, boneMatrix);
        bone.address = address;
        bones.push_back(std::move(bone));
        std::uint64_t child = doc.listFirst(offset, "Bone", "childbase");
        int guard = 0;
        while (child != 0 && guard++ < 10000)
        {
            self(self, child, index);
            int childOffset = 0;
            int childSdna = 0;
            int childAvail = 0;
            if (!doc.locate(child, childOffset, childSdna, childAvail))
            {
                break;
            }
            child = doc.readPtr(childOffset + nextOffset);
        }
    };
    std::uint64_t root = doc.listFirst(dataOffset, "bArmature", "bonebase");
    int rootGuard = 0;
    while (root != 0 && rootGuard++ < 10000)
    {
        walkBone(walkBone, root, -1);
        int rootOffset = 0;
        int rootSdna = 0;
        int rootAvail = 0;
        if (!doc.locate(root, rootOffset, rootSdna, rootAvail))
        {
            break;
        }
        root = doc.readPtr(rootOffset + nextOffset);
    }
    if (bones.empty())
    {
        result.error = "The armature has no bones";
        return false;
    }
    for (const Bone& bone : bones)
    {
        if (bone.inherit != 0)
        {
            note(result.warning, "Bone " + bone.name + " does not use full inherit scale.");
            break;
        }
    }
    for (const Bone& bone : bones)
    {
        if ((bone.flag & kBoneHinge) != 0)
        {
            note(result.warning, "Bone " + bone.name + " uses hinge.");
            break;
        }
    }

    if (poseAddress != 0)
    {
        int poseOffset = 0;
        int poseSdna = 0;
        int poseAvail = 0;
        const Field channelName = doc.field("bPoseChannel", "name");
        const Field channelRot = doc.field("bPoseChannel", "rotmode");
        const Field channelNext = doc.field("bPoseChannel", "next");
        if (doc.locate(poseAddress, poseOffset, poseSdna, poseAvail) && channelName.ok)
        {
            std::uint64_t channel = doc.listFirst(poseOffset, "bPose", "chanbase");
            int guard = 0;
            while (channel != 0 && guard++ < 10000)
            {
                int channelOffset = 0;
                int channelSdna = 0;
                int channelAvail = 0;
                if (!doc.locate(channel, channelOffset, channelSdna, channelAvail))
                {
                    break;
                }
                const std::string name = doc.readInline(channelOffset, channelName);
                const auto found = std::find_if(bones.begin(), bones.end(), [&](const Bone& bone) { return bone.name == name; });
                if (found != bones.end())
                {
                    std::uint64_t constraintAddr = doc.listFirst(channelOffset, "bPoseChannel", "constraints");
                    const Field constraintNext = doc.field("bConstraint", "next");
                    const Field constraintData = doc.field("bConstraint", "data");
                    const Field constraintType = doc.field("bConstraint", "type");
                    const Field constraintFlag = doc.field("bConstraint", "flag");
                    const Field ownSpace = doc.field("bConstraint", "ownspace");
                    const Field targetSpace = doc.field("bConstraint", "tarspace");
                    const Field enforce = doc.field("bConstraint", "enforce");
                    int constraintGuard = 0;
                    while (constraintAddr != 0 && constraintGuard++ < 1000)
                    {
                        int constraintOffset = 0;
                        int constraintSdna = 0;
                        int constraintAvail = 0;
                        if (!doc.locate(constraintAddr, constraintOffset, constraintSdna, constraintAvail))
                        {
                            break;
                        }
                        Constraint constraint;
                        constraint.type = doc.readInt(constraintOffset, constraintType);
                        constraint.flag = doc.readInt(constraintOffset, constraintFlag);
                        constraint.ownSpace = doc.readInt(constraintOffset, ownSpace);
                        constraint.targetSpace = doc.readInt(constraintOffset, targetSpace);
                        constraint.enforce = enforce.ok ? doc.readFloat(constraintOffset, enforce) : 1.f;
                        const std::uint64_t payload = doc.readPointer(constraintOffset, constraintData);
                        int payloadOffset = 0;
                        int payloadSdna = 0;
                        int payloadAvail = 0;
                        if (payload != 0 && doc.locate(payload, payloadOffset, payloadSdna, payloadAvail))
                        {
                            const std::string payloadName = doc.structName(payloadSdna);
                            if (payloadName == "bKinematicConstraint")
                            {
                                constraint.iterations = doc.readInt(payloadOffset, doc.field("bKinematicConstraint", "iterations"));
                                constraint.rootBone = doc.readInt(payloadOffset, doc.field("bKinematicConstraint", "rootbone"));
                                constraint.poleAngle = doc.readFloat(payloadOffset, doc.field("bKinematicConstraint", "poleangle"));
                                const int ikFlag = doc.readInt(payloadOffset, doc.field("bKinematicConstraint", "flag"));
                                constraint.useTail = (ikFlag & 1) != 0 || ikFlag == 0;
                                constraint.subtarget = doc.readInline(payloadOffset, doc.field("bKinematicConstraint", "subtarget"));
                                constraint.poleSubtarget = doc.readInline(payloadOffset, doc.field("bKinematicConstraint", "polesubtarget"));
                            }
                            else if (payloadName == "bRotateLikeConstraint")
                            {
                                constraint.rotFlag = doc.readInt(payloadOffset, doc.field("bRotateLikeConstraint", "flag"));
                                constraint.mix = doc.readInt(payloadOffset, doc.field("bRotateLikeConstraint", "mix_mode"));
                                constraint.eulerOrder = doc.readInt(payloadOffset, doc.field("bRotateLikeConstraint", "euler_order"));
                                constraint.subtarget = doc.readInline(payloadOffset, doc.field("bRotateLikeConstraint", "subtarget"));
                            }
                        }
                        if (constraint.type == 3 || constraint.type == 8)
                        {
                            found->constraints.push_back(std::move(constraint));
                        }
                        if (!constraintNext.ok)
                        {
                            break;
                        }
                        constraintAddr = doc.readPtr(constraintOffset + constraintNext.offset);
                    }
                }
                if (!channelNext.ok)
                {
                    break;
                }
                channel = doc.readPtr(channelOffset + channelNext.offset);
            }
        }
    }

    std::vector<Action> actions;
    const Field actionCurves = doc.field("bAction", "curves");
    const int actionLength = doc.structLength("bAction");
    for (const BlendDoc::Block& block : doc.blocks)
    {
        if (doc.structName(block.sdna) != "bAction" || actionLength <= 0)
        {
            continue;
        }
        for (int i = 0; i < block.count; ++i)
        {
            const int offset = block.data + i * actionLength;
            Action action;
            const Field actionId = doc.field("bAction", "id");
            action.name = idName(doc.readInline(offset + (actionId.ok ? actionId.offset : 0), idNameField));
            if (!actionCurves.ok)
            {
                continue;
            }
            const Field curveNext = doc.field("FCurve", "next");
            const Field rna = doc.field("FCurve", "rna_path");
            const Field arrayIndex = doc.field("FCurve", "array_index");
            const Field total = doc.field("FCurve", "totvert");
            const Field bezt = doc.field("FCurve", "bezt");
            const Field driver = doc.field("FCurve", "driver");
            std::uint64_t curveAddr = doc.readPointer(offset + actionCurves.offset, doc.field("ListBase", "first"));
            int guard = 0;
            while (curveAddr != 0 && guard++ < 100000)
            {
                int curveOffset = 0;
                int curveSdna = 0;
                int curveAvail = 0;
                if (!doc.locate(curveAddr, curveOffset, curveSdna, curveAvail))
                {
                    break;
                }
                const std::uint64_t driverPtr = doc.readPointer(curveOffset, driver);
                const std::uint64_t beztPtr = doc.readPointer(curveOffset, bezt);
                const std::string path = rna.pointer ? doc.readCString(doc.readPointer(curveOffset, rna), 512) : doc.readInline(curveOffset, rna);
                const auto open = path.find("pose.bones[\"");
                const auto close = open == std::string::npos ? std::string::npos : path.find("\"]", open + 12);
                if (open != std::string::npos && close != std::string::npos && !(driverPtr != 0 && beztPtr == 0))
                {
                    const std::string boneName = path.substr(open + 12, close - (open + 12));
                    const std::size_t dot = path.find('.', close + 2);
                    const std::string prop = dot == std::string::npos ? std::string{} : path.substr(dot + 1);
                    int property = -1;
                    if (prop == "location")
                    {
                        property = 0;
                    }
                    else if (prop == "rotation_quaternion")
                    {
                        property = 1;
                    }
                    else if (prop == "scale")
                    {
                        property = 2;
                    }
                    else if (prop == "rotation_euler")
                    {
                        property = 3;
                    }
                    int bone = -1;
                    for (int b = 0; b < static_cast<int>(bones.size()); ++b)
                    {
                        if (bones[static_cast<std::size_t>(b)].name == boneName)
                        {
                            bone = b;
                            break;
                        }
                    }
                    if (property >= 0 && bone >= 0 && beztPtr != 0)
                    {
                        int keyOffset = 0;
                        int keySdna = 0;
                        int keyAvail = 0;
                        if (doc.locate(beztPtr, keyOffset, keySdna, keyAvail))
                        {
                            const int keyCount = doc.readInt(curveOffset, total);
                            const int stride = doc.structLength("BezTriple");
                            const Field vec = doc.field("BezTriple", "vec");
                            const Field ipo = doc.field("BezTriple", "ipo");
                            if (stride > 0 && keyCount > 0 && keyCount < 1000000 && vec.ok && keyCount * stride <= keyAvail + stride)
                            {
                                Curve curve;
                                curve.bone = bone;
                                curve.property = property;
                                curve.index = doc.readInt(curveOffset, arrayIndex);
                                curve.keys.reserve(static_cast<std::size_t>(keyCount));
                                for (int k = 0; k < keyCount; ++k)
                                {
                                    const int at = keyOffset + k * stride + vec.offset;
                                    CurveKey key;
                                    key.leftX = doc.readF32(at);
                                    key.leftY = doc.readF32(at + 4);
                                    key.frame = doc.readF32(at + 12);
                                    key.value = doc.readF32(at + 16);
                                    key.rightX = doc.readF32(at + 24);
                                    key.rightY = doc.readF32(at + 28);
                                    key.ipo = ipo.ok ? doc.readInt(keyOffset + k * stride, ipo) : 2;
                                    if (key.ipo < 0 || key.ipo > 2)
                                    {
                                        key.ipo = 2;
                                    }
                                    curve.keys.push_back(key);
                                }
                                std::sort(curve.keys.begin(), curve.keys.end(), [](const CurveKey& a, const CurveKey& b) {
                                    return a.frame < b.frame;
                                });
                                action.curves.push_back(std::move(curve));
                            }
                        }
                    }
                }
                if (!curveNext.ok)
                {
                    break;
                }
                curveAddr = doc.readPtr(curveOffset + curveNext.offset);
            }
            if (!action.curves.empty())
            {
                actions.push_back(std::move(action));
            }
        }
    }

    const Field meshId = objectId;
    const Field totVert = doc.requireField("Mesh", "totvert");
    const Field totPoly = doc.requireField("Mesh", "totpoly");
    const Field totLoop = doc.requireField("Mesh", "totloop");
    const Field mvert = doc.requireField("Mesh", "mvert");
    const Field mloop = doc.requireField("Mesh", "mloop");
    const Field mpoly = doc.requireField("Mesh", "mpoly");
    const Field co = doc.requireField("MVert", "co");
    const Field loopVertex = doc.requireField("MLoop", "v");
    const Field loopStart = doc.requireField("MPoly", "loopstart");
    const Field polyCount = doc.requireField("MPoly", "totloop");
    if (!totVert.ok || !totPoly.ok || !totLoop.ok || !mvert.ok || !mloop.ok || !mpoly.ok || !co.ok || !loopVertex.ok ||
        !loopStart.ok || !polyCount.ok)
    {
        result.error = doc.error;
        return false;
    }
    const int vertStride = doc.structLength("MVert");
    const int loopStride = doc.structLength("MLoop");
    const int polyStride = doc.structLength("MPoly");
    const int deformStride = doc.structLength("MDeformVert");
    const int weightStride = doc.structLength("MDeformWeight");
    const Field dvert = doc.field("Mesh", "dvert");
    const Field weightPointer = doc.field("MDeformVert", "dw");
    const Field weightCount = doc.field("MDeformVert", "totweight");
    const Field defNr = doc.field("MDeformWeight", "def_nr");
    const Field weightValue = doc.field("MDeformWeight", "weight");
    const Field groupName = doc.field("bDeformGroup", "name");
    const Field groupNext = doc.field("bDeformGroup", "next");

    std::vector<Corner> corners;
    std::vector<std::uint32_t> indices;
    std::vector<BlendPiece> blendPieces;
    bool sawUv = false;
    bool warnedModifier = false;
    bool warnedSubsurf = false;
    for (const ObjectRef& item : objects)
    {
        if (item.type != 1)
        {
            continue;
        }
        if (!request.sourceNode.empty() && request.sourceNode != "." && item.name != request.sourceNode)
        {
            continue;
        }
        int meshOffset = 0;
        int meshSdna = 0;
        int meshAvail = 0;
        if (!doc.locate(item.data, meshOffset, meshSdna, meshAvail) || doc.structName(meshSdna) != "Mesh")
        {
            continue;
        }
        const int polys = doc.readInt(meshOffset, totPoly);
        if (polys <= 0)
        {
            continue;
        }
        Mirror mirror;
        bool hasArmature = item.parent == armatureAddress;
        bool sawArmatureModifier = false;
        std::uint64_t modifierAddr = doc.listFirst(item.offset, "Object", "modifiers");
        int guard = 0;
        while (modifierAddr != 0 && guard++ < 1000)
        {
            int modifierOffset = 0;
            int modifierSdna = 0;
            int modifierAvail = 0;
            if (!doc.locate(modifierAddr, modifierOffset, modifierSdna, modifierAvail))
            {
                break;
            }
            const Field embedded = doc.field(doc.structName(modifierSdna), "modifier");
            const int typeBase = modifierOffset + (embedded.ok ? embedded.offset : 0);
            const int type = doc.readInt(typeBase, modifierType);
            if (type == 8)
            {
                sawArmatureModifier = true;
                const Field target = doc.field(doc.structName(modifierSdna), "object");
                const std::uint64_t targetAddr = doc.readPointer(modifierOffset, target);
                if (targetAddr == armatureAddress || targetAddr == 0)
                {
                    hasArmature = true;
                }
            }
            else if (type == 5)
            {
                if (sawArmatureModifier)
                {
                    mirror.afterArmature = true;
                }
                mirror.on = true;
                const int flag = doc.readInt(modifierOffset, doc.field(doc.structName(modifierSdna), "flag"));
                const int axisField = doc.readInt(modifierOffset, doc.field(doc.structName(modifierSdna), "axis"));
                const float tolerance = doc.readFloat(modifierOffset, doc.field(doc.structName(modifierSdna), "tolerance"));
                int axis = -1;
                bool multi = false;
                auto take = [&](bool on, int which) {
                    if (!on)
                    {
                        return;
                    }
                    if (axis >= 0 && axis != which)
                    {
                        multi = true;
                    }
                    if (axis < 0)
                    {
                        axis = which;
                    }
                };
                take((flag & kMirrorAxisX) != 0, 0);
                take((flag & kMirrorAxisY) != 0, 1);
                take((flag & kMirrorAxisZ) != 0, 2);
                if (axis < 0)
                {
                    take((axisField & 1) != 0, 0);
                    take((axisField & 2) != 0, 1);
                    take((axisField & 4) != 0, 2);
                }
                mirror.axis = axis < 0 ? 0 : axis;
                mirror.groups = (flag & kMirrorVGroup) != 0;
                mirror.noMerge = (flag & kMirrorNoMerge) != 0;
                mirror.tolerance = tolerance > 0.f ? tolerance : 0.001f;
                if (multi)
                {
                    note(result.warning, "Mirror uses more than one axis; the first axis is used.");
                }
            }
            else if (type == 1)
            {
                if (!warnedSubsurf)
                {
                    warnedSubsurf = true;
                    note(result.warning, "Subsurf was not applied.");
                }
            }
            else if (!warnedModifier)
            {
                warnedModifier = true;
                note(result.warning, "A modifier was left unevaluated.");
            }
            const Field next = doc.field(doc.structName(modifierSdna), "next");
            const Field embeddedNext = doc.field("ModifierData", "next");
            if (next.ok)
            {
                modifierAddr = doc.readPtr(modifierOffset + next.offset);
            }
            else if (embedded.ok && embeddedNext.ok)
            {
                modifierAddr = doc.readPtr(typeBase + embeddedNext.offset);
            }
            else
            {
                break;
            }
        }
        if (!hasArmature)
        {
            continue;
        }
        if (mirror.afterArmature)
        {
            note(result.warning, "Mirror after the armature is baked into the bind mesh.");
        }

        const int vertCount = doc.readInt(meshOffset, totVert);
        const int loopCount = doc.readInt(meshOffset, totLoop);
        int vertOffset = 0;
        int vertSdna = 0;
        int vertAvail = 0;
        int loopOffset = 0;
        int loopSdna = 0;
        int loopAvail = 0;
        int polyOffset = 0;
        int polySdna = 0;
        int polyAvail = 0;
        if (vertCount <= 0 || loopCount <= 0 || !doc.locate(doc.readPointer(meshOffset, mvert), vertOffset, vertSdna, vertAvail) ||
            !doc.locate(doc.readPointer(meshOffset, mloop), loopOffset, loopSdna, loopAvail) ||
            !doc.locate(doc.readPointer(meshOffset, mpoly), polyOffset, polySdna, polyAvail))
        {
            note(result.warning, "Mesh " + item.name + " has no loop data.");
            continue;
        }

        std::vector<std::string> groups;
        std::unordered_map<std::string, int> groupOf;
        if (groupName.ok && groupNext.ok)
        {
            std::uint64_t group = doc.listFirst(meshOffset, "Mesh", "vertex_group_names");
            int groupGuard = 0;
            while (group != 0 && groupGuard++ < 10000)
            {
                int groupOffset = 0;
                int groupSdna = 0;
                int groupAvail = 0;
                if (!doc.locate(group, groupOffset, groupSdna, groupAvail))
                {
                    break;
                }
                const std::string name = doc.readInline(groupOffset, groupName);
                groupOf.emplace(name, static_cast<int>(groups.size()));
                groups.push_back(name);
                group = doc.readPtr(groupOffset + groupNext.offset);
            }
        }
        std::unordered_map<std::string, int> boneOf;
        for (int b = 0; b < static_cast<int>(bones.size()); ++b)
        {
            boneOf.emplace(bones[static_cast<std::size_t>(b)].name, b);
        }
        auto influencesFor = [&](int vertex, bool mirrored, std::vector<std::pair<int, float>>& out) {
            out.clear();
            if (!dvert.ok || !weightPointer.ok || !weightCount.ok || !defNr.ok || !weightValue.ok || deformStride <= 0)
            {
                return;
            }
            const std::uint64_t deformAddr = doc.readPointer(meshOffset, dvert);
            int deformOffset = 0;
            int deformSdna = 0;
            int deformAvail = 0;
            if (deformAddr == 0 || !doc.locate(deformAddr, deformOffset, deformSdna, deformAvail))
            {
                return;
            }
            if (vertex < 0 || (vertex + 1) * deformStride > deformAvail + deformStride)
            {
                return;
            }
            const int at = deformOffset + vertex * deformStride;
            const int count = doc.readInt(at, weightCount);
            const std::uint64_t weights = doc.readPointer(at, weightPointer);
            int weightOffset = 0;
            int weightSdna = 0;
            int weightAvail = 0;
            if (count <= 0 || weights == 0 || !doc.locate(weights, weightOffset, weightSdna, weightAvail) || weightStride <= 0)
            {
                return;
            }
            for (int w = 0; w < count && (w + 1) * weightStride <= weightAvail + weightStride; ++w)
            {
                const int weightAt = weightOffset + w * weightStride;
                int group = doc.readInt(weightAt, defNr);
                const float value = doc.readFloat(weightAt, weightValue);
                if (group < 0 || group >= static_cast<int>(groups.size()) || value <= 0.f)
                {
                    continue;
                }
                std::string name = groups[static_cast<std::size_t>(group)];
                if (mirrored && mirror.groups)
                {
                    const std::string swapped = swapSide(name);
                    const auto swappedIndex = groupOf.find(swapped);
                    if (swappedIndex != groupOf.end())
                    {
                        name = swapped;
                    }
                }
                const auto bone = boneOf.find(name);
                if (bone == boneOf.end())
                {
                    continue;
                }
                out.emplace_back(bone->second, value);
            }
        };

        std::vector<float> uv;
        const Field ldata = doc.field("Mesh", "ldata");
        const Field layers = doc.field("CustomData", "layers");
        const Field layerCount = doc.field("CustomData", "totlayer");
        const Field layerType = doc.field("CustomDataLayer", "type");
        const Field layerData = doc.field("CustomDataLayer", "data");
        const int layerStride = doc.structLength("CustomDataLayer");
        const Field uvField = doc.field("MLoopUV", "uv");
        const int uvStride = doc.structLength("MLoopUV");
        if (ldata.ok && layers.ok && layerCount.ok && layerType.ok && layerData.ok && layerStride > 0 && uvField.ok && uvStride > 0)
        {
            const int custom = meshOffset + ldata.offset;
            const int count = doc.readInt(custom, layerCount);
            const std::uint64_t layerAddr = doc.readPointer(custom, layers);
            int layerOffset = 0;
            int layerSdna = 0;
            int layerAvail = 0;
            if (count > 0 && doc.locate(layerAddr, layerOffset, layerSdna, layerAvail))
            {
                for (int layer = 0; layer < count; ++layer)
                {
                    const int at = layerOffset + layer * layerStride;
                    if (doc.readInt(at, layerType) != 16)
                    {
                        continue;
                    }
                    const std::uint64_t uvAddr = doc.readPointer(at, layerData);
                    int uvOffset = 0;
                    int uvSdna = 0;
                    int uvAvail = 0;
                    if (uvAddr != 0 && doc.locate(uvAddr, uvOffset, uvSdna, uvAvail) && loopCount * uvStride <= uvAvail + uvStride)
                    {
                        uv.resize(static_cast<std::size_t>(loopCount) * 2);
                        for (int loop = 0; loop < loopCount; ++loop)
                        {
                            uv[static_cast<std::size_t>(loop) * 2] = doc.readF32(uvOffset + loop * uvStride + uvField.offset);
                            uv[static_cast<std::size_t>(loop) * 2 + 1] = doc.readF32(uvOffset + loop * uvStride + uvField.offset + 4);
                        }
                        sawUv = true;
                        break;
                    }
                }
            }
        }

        auto cornerFrom = [&](int loop, bool mirrored) {
            Corner corner;
            const int vertex = static_cast<int>(doc.readU32(loopOffset + loop * loopStride + loopVertex.offset));
            mh::vector3 local{};
            if (vertex >= 0 && vertStride > 0 && (vertex + 1) * vertStride <= vertAvail + vertStride)
            {
                const int at = vertOffset + vertex * vertStride + co.offset;
                local = {doc.readF32(at), doc.readF32(at + 4), doc.readF32(at + 8)};
            }
            const float component = mirror.axis == 0 ? local.x : mirror.axis == 1 ? local.y : local.z;
            const bool seam = mirror.on && !mirror.noMerge && std::fabs(component) <= mirror.tolerance;
            if (mirrored && !seam)
            {
                if (mirror.axis == 0)
                {
                    local.x = -local.x;
                }
                else if (mirror.axis == 1)
                {
                    local.y = -local.y;
                }
                else
                {
                    local.z = -local.z;
                }
            }
            const mh::vector3 armSpace = transformPoint(inverseArmature, transformPoint(item.matrix, local));
            corner.vertex.position = armSpace;
            if (sawUv && static_cast<std::size_t>(loop) * 2 + 1 < uv.size())
            {
                corner.vertex.texCoord = {uv[static_cast<std::size_t>(loop) * 2], uv[static_cast<std::size_t>(loop) * 2 + 1]};
            }
            std::vector<std::pair<int, float>> influences;
            influencesFor(vertex, mirrored && !seam, influences);
            keepTopWeights(corner.bones, corner.weights, influences);
            return corner;
        };

        const std::uint32_t cornerBegin = static_cast<std::uint32_t>(corners.size());
        const std::uint32_t indexBegin = static_cast<std::uint32_t>(indices.size());
        for (int poly = 0; poly < polys; ++poly)
        {
            if ((poly + 1) * polyStride > polyAvail + polyStride)
            {
                break;
            }
            const int at = polyOffset + poly * polyStride;
            const int start = doc.readInt(at, loopStart);
            const int count = doc.readInt(at, polyCount);
            if (count < 3 || start < 0 || start + count > loopCount)
            {
                continue;
            }
            std::vector<std::uint32_t> polyCorners;
            polyCorners.reserve(static_cast<std::size_t>(count));
            for (int loop = 0; loop < count; ++loop)
            {
                polyCorners.push_back(static_cast<std::uint32_t>(corners.size()));
                corners.push_back(cornerFrom(start + loop, false));
            }
            fan(indices, polyCorners);
            if (!mirror.on)
            {
                continue;
            }
            bool offAxis = false;
            for (int loop = 0; loop < count; ++loop)
            {
                const int vertex = static_cast<int>(doc.readU32(loopOffset + (start + loop) * loopStride + loopVertex.offset));
                if (vertex < 0 || (vertex + 1) * vertStride > vertAvail + vertStride)
                {
                    continue;
                }
                const int coAt = vertOffset + vertex * vertStride + co.offset;
                const float component = mirror.axis == 0 ? doc.readF32(coAt) : mirror.axis == 1 ? doc.readF32(coAt + 4) : doc.readF32(coAt + 8);
                if (mirror.noMerge || std::fabs(component) > mirror.tolerance)
                {
                    offAxis = true;
                    break;
                }
            }
            if (!offAxis)
            {
                continue;
            }
            std::vector<std::uint32_t> mirrored;
            mirrored.reserve(static_cast<std::size_t>(count));
            for (int loop = count - 1; loop >= 0; --loop)
            {
                mirrored.push_back(static_cast<std::uint32_t>(corners.size()));
                corners.push_back(cornerFrom(start + loop, true));
            }
            fan(indices, mirrored);
        }
        const auto cornerCount = static_cast<std::uint32_t>(corners.size()) - cornerBegin;
        const auto indexCount = static_cast<std::uint32_t>(indices.size()) - indexBegin;
        if (cornerCount > 0 && indexCount > 0)
        {
            BlendPiece piece;
            piece.name = item.name;
            piece.address = item.address;
            piece.parent = item.parent;
            piece.cornerBegin = cornerBegin;
            piece.cornerCount = cornerCount;
            piece.indexBegin = indexBegin;
            piece.indexCount = indexCount;
            blendPieces.push_back(std::move(piece));
        }
        (void)meshId;
    }
    if (corners.empty())
    {
        result.error = "No skinned mesh in this .blend";
        return false;
    }
    if (!sawUv)
    {
        note(result.warning, "No UV map; texture coordinates were left empty.");
    }

    float maxAbs = 0.f;
    for (Corner& corner : corners)
    {
        corner.vertex.position = axisPoint(corner.vertex.position, request.axis);
        maxAbs = std::max(maxAbs, std::fabs(corner.vertex.position.x));
        maxAbs = std::max(maxAbs, std::fabs(corner.vertex.position.y));
        maxAbs = std::max(maxAbs, std::fabs(corner.vertex.position.z));
    }
    float baked = request.scale > 0.f ? request.scale : 1.f;
    if (request.fitOversized)
    {
        baked = reasonableImportScale(maxAbs);
    }
    for (Corner& corner : corners)
    {
        corner.vertex.position *= baked;
        if (sawUv)
        {
            corner.vertex.texCoord.y = 1.f - corner.vertex.texCoord.y;
        }
    }

    std::vector<mh::Vertex> vertices;
    vertices.reserve(corners.size());
    for (const Corner& corner : corners)
    {
        vertices.push_back(corner.vertex);
    }
    mh::recalculateMeshBasis(vertices, indices);

    mh::MeshSkin skin;
    skin.nodes.reserve(bones.size());
    std::vector<mh::Matrix4> engineBind(bones.size(), mh::Matrix4::identity());
    for (int i = 0; i < static_cast<int>(bones.size()); ++i)
    {
        engineBind[static_cast<std::size_t>(i)] = toEngine(bones[static_cast<std::size_t>(i)].arm, request.axis, baked);
    }
    for (int i = 0; i < static_cast<int>(bones.size()); ++i)
    {
        const int parent = bones[static_cast<std::size_t>(i)].parent;
        const mh::Matrix4 local = parent >= 0 ? engineBind[static_cast<std::size_t>(parent)].inverse() * engineBind[static_cast<std::size_t>(i)] :
                                                 engineBind[static_cast<std::size_t>(i)];
        mh::SkinNode node;
        node.parent = parent;
        node.path = parent >= 0 ? std::string{} : bones[static_cast<std::size_t>(i)].name;
        decomposeBind(local, node.position, node.rotation, node.scale);
        skin.nodes.push_back(std::move(node));
    }
    for (int i = 0; i < static_cast<int>(bones.size()); ++i)
    {
        if (bones[static_cast<std::size_t>(i)].parent >= 0)
        {
            skin.nodes[static_cast<std::size_t>(i)].path =
                skin.nodes[static_cast<std::size_t>(bones[static_cast<std::size_t>(i)].parent)].path + "/" +
                bones[static_cast<std::size_t>(i)].name;
        }
    }

    std::vector<char> used(bones.size(), 0);
    for (const Corner& corner : corners)
    {
        for (int slot = 0; slot < 4; ++slot)
        {
            if (corner.bones[slot] >= 0 && corner.weights[slot] > 0.f)
            {
                used[static_cast<std::size_t>(corner.bones[slot])] = 1;
            }
        }
    }
    std::vector<int> boneToBinding(bones.size(), -1);
    for (int i = 0; i < static_cast<int>(bones.size()); ++i)
    {
        if (used[static_cast<std::size_t>(i)] == 0)
        {
            continue;
        }
        boneToBinding[static_cast<std::size_t>(i)] = static_cast<int>(skin.bindings.size());
        mh::SkinBinding binding;
        binding.node = i;
        binding.offset = engineBind[static_cast<std::size_t>(i)].inverse();
        skin.bindings.push_back(binding);
    }
    skin.joints.assign(vertices.size() * 4, 0xffff);
    skin.weights.assign(vertices.size() * 4, 0.f);
    for (std::size_t i = 0; i < corners.size(); ++i)
    {
        for (int slot = 0; slot < 4; ++slot)
        {
            const int bone = corners[i].bones[slot];
            const std::size_t at = i * 4 + static_cast<std::size_t>(slot);
            if (bone < 0 || boneToBinding[static_cast<std::size_t>(bone)] < 0 || corners[i].weights[slot] <= 0.f)
            {
                continue;
            }
            skin.joints[at] = static_cast<std::uint16_t>(boneToBinding[static_cast<std::size_t>(bone)]);
            skin.weights[at] = corners[i].weights[slot];
        }
    }
    if (skin.bindings.empty())
    {
        result.error = "The armature has no vertex weights";
        return false;
    }

    const bool splitPieces = blendPieces.size() > 1 && request.meshOutput.empty() &&
                             (request.sourceNode.empty() || request.sourceNode == ".");
    std::filesystem::path meshPath;
    std::error_code ec;
    if (splitPieces)
    {
        if (!writeBlendPieces(request, vertices, indices, skin, blendPieces, meshPath, result))
        {
            return false;
        }
    }
    else
    {
        meshPath = request.meshOutput.empty() ? projectContentDir(request.contentDir) / (request.meshId + ".mhmesh")
                                              : request.meshOutput;
        if (meshPath.is_relative())
        {
            meshPath = request.contentDir / meshPath;
        }
    }
    std::filesystem::create_directories(meshPath.parent_path(), ec);
    mh::Mesh mesh;
    mesh.setVertices(std::move(vertices));
    mesh.setIndices(std::move(indices));
    mesh.addSubMesh({"", 0, mesh.indexCount()});
    mesh.setSkin(std::move(skin));
    if (!mesh.hasSkin())
    {
        result.error = "Skin was rejected";
        return false;
    }
    if (!splitPieces && !mh::writeMeshBinary(mesh, meshPath))
    {
        result.error = "Could not write " + mh::pathToUtf8(meshPath.filename());
        return false;
    }

    BakedRig rig;
    rig.bones = std::move(bones);
    rig.armature = armatureMatrix;
    rig.warning = &result.warning;
    rig.rest.resize(rig.bones.size());
    rig.children.resize(rig.bones.size());
    rig.location.assign(rig.bones.size(), {});
    rig.rotation.assign(rig.bones.size(), {});
    rig.scale.assign(rig.bones.size(), {});
    for (int i = 0; i < static_cast<int>(rig.bones.size()); ++i)
    {
        const int parent = rig.bones[static_cast<std::size_t>(i)].parent;
        rig.rest[static_cast<std::size_t>(i)] =
            parent >= 0 ? rig.bones[static_cast<std::size_t>(parent)].arm.inverse() * rig.bones[static_cast<std::size_t>(i)].arm :
                          rig.bones[static_cast<std::size_t>(i)].arm;
        if (parent >= 0)
        {
            rig.children[static_cast<std::size_t>(parent)].push_back(i);
        }
    }
    for (const Action& action : actions)
    {
        for (const Curve& curve : action.curves)
        {
            if (curve.bone < 0 || curve.bone >= static_cast<int>(rig.bones.size()))
            {
                continue;
            }
            if (curve.property == 0)
            {
                rig.location[static_cast<std::size_t>(curve.bone)].push_back(&curve);
            }
            else if (curve.property == 1)
            {
                rig.rotation[static_cast<std::size_t>(curve.bone)].push_back(&curve);
            }
            else if (curve.property == 2)
            {
                rig.scale[static_cast<std::size_t>(curve.bone)].push_back(&curve);
            }
        }
    }

    const Field frames = doc.field("RenderData", "frs_sec");
    const Field frameBase = doc.field("RenderData", "frs_sec_base");
    float fps = 24.f;
    for (const BlendDoc::Block& block : doc.blocks)
    {
        if (doc.structName(block.sdna) != "Scene" || block.count <= 0)
        {
            continue;
        }
        const Field render = doc.field("Scene", "r");
        if (!render.ok || !frames.ok)
        {
            break;
        }
        const int sec = doc.readInt(block.data + render.offset, frames);
        const float base = frameBase.ok ? doc.readFloat(block.data + render.offset, frameBase) : 1.f;
        if (sec > 0)
        {
            fps = static_cast<float>(sec) / (std::fabs(base) > 1.0e-6f ? base : 1.f);
        }
        break;
    }

    std::vector<std::string> usedNames;
    for (Action& action : actions)
    {
        for (int i = 0; i < static_cast<int>(rig.bones.size()); ++i)
        {
            rig.location[static_cast<std::size_t>(i)].clear();
            rig.rotation[static_cast<std::size_t>(i)].clear();
            rig.scale[static_cast<std::size_t>(i)].clear();
        }
        float minFrame = 0.f;
        float maxFrame = 0.f;
        bool any = false;
        for (const Curve& curve : action.curves)
        {
            if (curve.bone < 0)
            {
                continue;
            }
            if (curve.property == 0)
            {
                rig.location[static_cast<std::size_t>(curve.bone)].push_back(&curve);
            }
            else if (curve.property == 1)
            {
                rig.rotation[static_cast<std::size_t>(curve.bone)].push_back(&curve);
            }
            else if (curve.property == 2)
            {
                rig.scale[static_cast<std::size_t>(curve.bone)].push_back(&curve);
            }
            for (const CurveKey& key : curve.keys)
            {
                if (!any || key.frame < minFrame)
                {
                    minFrame = key.frame;
                }
                if (!any || key.frame > maxFrame)
                {
                    maxFrame = key.frame;
                }
                any = true;
            }
        }
        if (!any)
        {
            continue;
        }
        const int first = static_cast<int>(std::floor(minFrame));
        const int last = static_cast<int>(std::ceil(maxFrame));
        const int framesInClip = std::max(1, last - first + 1);
        std::vector<std::vector<mh::vector3>> positions(rig.bones.size());
        std::vector<std::vector<mh::quaternion>> rotations(rig.bones.size());
        std::vector<std::vector<mh::vector3>> scales(rig.bones.size());
        std::vector<char> moving(rig.bones.size(), 0);
        for (int frame = first; frame <= last; ++frame)
        {
            const std::vector<mh::Matrix4> posed = rig.poseAt(action, static_cast<float>(frame));
            std::vector<mh::Matrix4> engine(posed.size());
            for (std::size_t i = 0; i < posed.size(); ++i)
            {
                engine[i] = toEngine(posed[i], request.axis, baked);
            }
            for (int i = 0; i < static_cast<int>(rig.bones.size()); ++i)
            {
                const int parent = rig.bones[static_cast<std::size_t>(i)].parent;
                const mh::Matrix4 local =
                    parent >= 0 ? engine[static_cast<std::size_t>(parent)].inverse() * engine[static_cast<std::size_t>(i)] : engine[static_cast<std::size_t>(i)];
                mh::vector3 position;
                mh::quaternion rotation;
                mh::vector3 scale;
                decomposeBind(local, position, rotation, scale);
                if (!rotations[static_cast<std::size_t>(i)].empty() && quatDot(rotations[static_cast<std::size_t>(i)].back(), rotation) < 0.f)
                {
                    rotation = {-rotation.x, -rotation.y, -rotation.z, -rotation.w};
                }
                else if (rotations[static_cast<std::size_t>(i)].empty() &&
                         quatDot(mesh.skin()->nodes[static_cast<std::size_t>(i)].rotation, rotation) < 0.f)
                {
                    rotation = {-rotation.x, -rotation.y, -rotation.z, -rotation.w};
                }
                const mh::SkinNode& bind = mesh.skin()->nodes[static_cast<std::size_t>(i)];
                if (!sameVec(position, bind.position) || !sameVec(scale, bind.scale) || std::fabs(quatDot(rotation, bind.rotation)) <= 0.9999f)
                {
                    moving[static_cast<std::size_t>(i)] = 1;
                }
                positions[static_cast<std::size_t>(i)].push_back(position);
                rotations[static_cast<std::size_t>(i)].push_back(rotation);
                scales[static_cast<std::size_t>(i)].push_back(scale);
            }
        }

        nlohmann::json json = nlohmann::json::object();
        json["duration"] = static_cast<float>(last - first) / fps;
        nlohmann::json tracks = nlohmann::json::array();
        for (int i = 0; i < static_cast<int>(rig.bones.size()); ++i)
        {
            if (moving[static_cast<std::size_t>(i)] == 0)
            {
                continue;
            }
            nlohmann::json track = nlohmann::json::object();
            track["path"] = mesh.skin()->nodes[static_cast<std::size_t>(i)].path;
            nlohmann::json positionKeys = nlohmann::json::array();
            nlohmann::json rotationKeys = nlohmann::json::array();
            nlohmann::json scaleKeys = nlohmann::json::array();
            for (int frame = 0; frame < framesInClip; ++frame)
            {
                const float time = static_cast<float>(frame) / fps;
                const mh::vector3& position = positions[static_cast<std::size_t>(i)][static_cast<std::size_t>(frame)];
                const mh::quaternion& rotation = rotations[static_cast<std::size_t>(i)][static_cast<std::size_t>(frame)];
                const mh::vector3& scale = scales[static_cast<std::size_t>(i)][static_cast<std::size_t>(frame)];
                positionKeys.push_back({{"t", time}, {"v", nlohmann::json::array({position.x, position.y, position.z})}});
                rotationKeys.push_back({{"t", time}, {"v", nlohmann::json::array({rotation.x, rotation.y, rotation.z, rotation.w})}});
                scaleKeys.push_back({{"t", time}, {"v", nlohmann::json::array({scale.x, scale.y, scale.z})}});
            }
            track["positions"] = std::move(positionKeys);
            track["rotations"] = std::move(rotationKeys);
            track["scales"] = std::move(scaleKeys);
            tracks.push_back(std::move(track));
        }
        json["tracks"] = std::move(tracks);
        json["events"] = nlohmann::json::array();

        std::string clipName = sanitizeClip(action.name);
        if (std::find(usedNames.begin(), usedNames.end(), clipName) != usedNames.end())
        {
            int suffix = 2;
            while (std::find(usedNames.begin(), usedNames.end(), clipName + "_" + std::to_string(suffix)) != usedNames.end())
            {
                ++suffix;
            }
            clipName += "_" + std::to_string(suffix);
        }
        usedNames.push_back(clipName);
        const std::string fileName = request.meshId + "_" + clipName + ".mhclip";
        const std::filesystem::path clipPath = meshPath.parent_path() / fileName;
        std::ofstream out(clipPath, std::ios::trunc);
        if (!out)
        {
            note(result.warning, "Could not write " + fileName);
            continue;
        }
        out << json.dump(2);
        mh::invalidateAnimationClip(clipPath);
        result.clipFiles.push_back(relativeTo(request.contentDir, clipPath));
    }

    if (request.archiveSource)
    {
        const std::filesystem::path sourceDir = request.contentDir / "Source";
        std::filesystem::create_directories(sourceDir, ec);
        const std::filesystem::path dest = sourceDir / request.modelPath.filename();
        if (!sameFile(request.modelPath, dest))
        {
            std::filesystem::copy_file(request.modelPath, dest, std::filesystem::copy_options::overwrite_existing, ec);
        }
        if (!ec)
        {
            result.sourceFile = std::string("Source/") + mh::pathToUtf8(request.modelPath.filename());
        }
    }

    result.meshId = request.meshId;
    result.meshFile = relativeTo(request.contentDir, meshPath);
    result.importScale = baked;
    result.skinned = true;
    result.ok = true;
    return true;
}

}

bool blendFileExtension(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    for (char& c : ext)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return ext == ".blend";
}

void setBlendConstraintSolve(bool enabled)
{
    constraintSolve() = enabled;
}

ModelImportResult importBlendFile(const ModelImportRequest& request)
{
    ModelImportResult result;
    result.meshId = request.meshId;
    if (request.meshId.empty())
    {
        result.error = "Mesh id is empty";
        return result;
    }
    BlendDoc doc;
    if (!doc.load(request.modelPath))
    {
        result.error = doc.error.empty() ? "Could not read .blend" : doc.error;
        return result;
    }
    if (!cookBlend(doc, request, result))
    {
        if (result.error.empty())
        {
            result.error = doc.error.empty() ? "Could not cook .blend" : doc.error;
        }
        result.ok = false;
    }
    return result;
}
