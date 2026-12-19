// The 3D armor viewer screen: full window, a top bar with "<- Tech tree", the model panel on the
// right, and the collision model with orbit camera and hover picking.
#pragma once
#include <string>
#include <vector>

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
    struct Vertex { float pos[3], nrm[3], col[3], gid; };
    struct Camera { V3 eye, f, s, u; float mvp[16]; float t, aspect; };

    void configure(bool resetCamera);
    void recolor();
    void rebuildBuffers();
    void frameCamera();
    Camera camera() const;
    int pick(float mx, float my) const;
    void modelPanel(Context& ctx, float top);

    std::string id_;
    wot::Vehicle vehicle_;
    wot::MeshCache meshes_;
    std::vector<wot::ArmorGroup> groups_;
    std::vector<float> groupColor_;
    int chassis_ = 0, turret_ = 0, gun_ = 0;
    bool partVisible_[4] = {true, true, true, true};
    bool edges_ = true, highlightPrimary_ = false;
    int colorMode_ = 0;
    std::vector<float> distinct_;
    float maxThickness_ = 50;

    sg_pipeline meshPip_ = {}, linePip_ = {};
    sg_buffer meshBuf_ = {}, lineBuf_ = {};
    int meshVerts_ = 0, lineVerts_ = 0;
    std::vector<Vertex> cpuVerts_;
    std::vector<int> cpuGroup_;

    V3 target_ = {0, 1, 0};
    float yaw_ = 2.4f, pitch_ = 0.35f, dist_ = 12;
    bool dragRotate_ = false, dragPan_ = false;
    float mouseX_ = 0, mouseY_ = 0;
    int hover_ = -1;
};

}  // namespace app
