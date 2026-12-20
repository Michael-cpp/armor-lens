// The 3D armor viewer screen: full window, a top bar with "<- Tech tree", the model panel on the
// right, and the collision model with orbit camera and hover picking.
#pragma once
#include <string>
#include <vector>

#include "ballistics.h"
#include "context.h"
#include "sokol_app.h"
#include "sokol_gfx.h"

namespace app {

class Viewer {
public:
    void init();   // after sg_setup
    void shutdown();
    // Loads a vehicle and its collision models. Returns "" or an error message.
    std::string open(Context& ctx, const std::string& id);
    // Draws the UI. Returns true when the user asked to go back to the tree.
    bool ui(Context& ctx);
    void render();  // 3D, inside the render pass
    void event(const sapp_event* e, bool uiWantsMouse);
    const std::string& vehicleId() const { return id_; }

    struct V3 { float x, y, z; };

private:
    struct Vertex { float pos[3], nrm[3], col[3], gid, key; };  // key: legend entry
    struct Camera { V3 eye, f, s, u; float mvp[16]; float t, aspect; };

    void configure(bool resetCamera);
    void recolor();
    void rebuildBuffers();
    void frameCamera();
    Camera camera() const;
    int pick(float mx, float my) const;
    void modelPanel(Context& ctx, float top);
    void uploadMesh();

    // penetration mode
    enum class Mode { Armor, Penetration };
    void setMode(Mode m);
    std::string setAttacker(Context& ctx, const std::string& id);
    void loadAttackerShells(Context& ctx);
    void attackerPicker(Context& ctx, float rem, float right, float top);
    void updatePenetration();
    wot::ShotResult traceShot(V3 eye, V3 dir) const;  // view space
    const wot::Shell* shell() const { return shell_ >= 0 && shell_ < (int)shells_.size() ? &shells_[shell_] : nullptr; }
    void chanceColor(float chance, float out[3]) const;
    void penetrationTooltip(Context& ctx);

    std::string id_;
    wot::Vehicle vehicle_;
    wot::MeshCache meshes_;
    std::vector<wot::ArmorGroup> groups_;
    std::vector<float> groupColor_;
    int chassis_ = 0, turret_ = 0, gun_ = 0;
    bool partVisible_[4] = {true, true, true, true};
    bool edges_ = true, highlightPrimary_ = false;
    std::vector<float> distinct_;

    sg_pipeline meshPip_ = {}, linePip_ = {};
    sg_buffer meshBuf_ = {}, lineBuf_ = {};
    int meshVerts_ = 0, lineVerts_ = 0;
    std::vector<Vertex> cpuVerts_;
    std::vector<int> cpuGroup_;

    V3 target_ = {0, 1, 0};
    float yaw_ = 0.74f, pitch_ = 0.35f, dist_ = 12;
    bool dragRotate_ = false, dragPan_ = false;
    float mouseX_ = 0, mouseY_ = 0;
    int hover_ = -1;
    int legendHover_ = -1;             // legend entry under the mouse (-1 = none)
    std::vector<int> groupKey_;        // legend entry per group

    Mode mode_ = Mode::Armor;
    std::string attackerId_, attackerError_;
    wot::Vehicle attacker_;
    std::vector<wot::Component> attackerGuns_;   // every gun of every turret, once
    int attackerGun_ = 0;
    std::vector<wot::Shell> shells_;
    int shell_ = 0;
    float distance_ = 100;                       // m
    wot::TriangleBvh bvh_;                       // visible triangles in game space, cpu triangle order
    bool penDirty_ = true;
    V3 penEye_ = {1e30f, 0, 0};
    std::vector<unsigned char> chanceRamp_;      // the game's penetration-chance gradient, rgba
    char attackerSearch_[64] = {};
    int filterTier_ = 0, filterClass_ = 0, filterNation_ = 0;
    std::vector<int> attackerOrder_;             // vehicles sorted for the picker
};

}  // namespace app
