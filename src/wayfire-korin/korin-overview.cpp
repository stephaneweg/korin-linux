/*
 * korin-overview : la vue d'ensemble de Korin pour Wayfire 0.9 (Debian Trixie).
 *
 * Le carrousel des bureaux de Korin OS : le bureau courant se réduit de tout l'écran à
 * sa place au centre (280 ms, « ease out » cubique) pendant que ses voisins entrent par
 * les côtés ; la molette, les flèches ou un clic sur un voisin font défiler (260 ms) ;
 * un clic sur le bureau du milieu l'active (sur une fenêtre : la ramène devant) ; Échap
 * revient au bureau de départ ; la fermeture (240 ms) fait l'inverse.
 *
 * Chaque bureau est rendu dans une texture par un flux qui ne prend que le fond d'écran
 * (couche du fond) et les fenêtres (couche de travail) : ni la barre, ni le dash, ni les
 * volets n'apparaissent dans les miniatures. Le carrousel est posé dans la couche du haut,
 * derrière la barre de menus ; la saisie est prise sous cette couche (comme scale) : la
 * barre, le dash et la grille des applications de korin-overview (GTK, couche du dessus)
 * restent au-dessus et répondent normalement.
 *
 * Piloté par l'IPC : korin-overview/toggle, open, close, apps {"on": bool} (la grille des
 * applications est ouverte : le carrousel s'efface), state ; l'état est publié par
 * l'évènement plugin-activation-state-changed (plugin « korin-overview »).
 */

#include <wayfire/core.hpp>
#include <wayfire/debug.hpp>
#include <wayfire/img.hpp>
#include <wayfire/opengl.hpp>
#include <wayfire/output.hpp>
#include <wayfire/output-layout.hpp>
#include <wayfire/workarea.hpp>
#include <wayfire/per-output-plugin.hpp>
#include <wayfire/plugin.hpp>
#include <wayfire/region.hpp>
#include <wayfire/render-manager.hpp>
#include <wayfire/scene-operations.hpp>
#include <wayfire/scene-render.hpp>
#include <wayfire/scene.hpp>
#include <wayfire/seat.hpp>
#include <wayfire/signal-definitions.hpp>
#include <wayfire/toplevel-view.hpp>
#include <wayfire/util.hpp>
#include <wayfire/view.hpp>
#include <wayfire/window-manager.hpp>
#include <wayfire/workspace-set.hpp>
#include <wayfire/plugins/common/input-grab.hpp>
#include <wayfire/plugins/common/shared-core-data.hpp>
#include <wayfire/plugins/common/util.hpp>
#include <wayfire/plugins/ipc/ipc-helpers.hpp>
#include <wayfire/plugins/ipc/ipc-method-repository.hpp>

#include <linux/input-event-codes.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <vector>

namespace korin
{
/* ---- les réglages (ceux de Korin OS) -------------------------------------------- */

constexpr int OPEN_MS   = 280;
constexpr int CLOSE_MS  = 240;
constexpr int SCROLL_MS = 260;
constexpr int APPS_MS   = 300;
constexpr double THUMB_SCALE = 0.62;   /* le bureau du milieu : 62 % de l'écran */
constexpr double GAP_RATIO   = 0.045;  /* écart entre deux bureaux : 4,5 % de la largeur */
constexpr double CENTER_Y    = 0.465;  /* centre vertical du carrousel (le dash est en bas) */
constexpr double NEIGHBOR_DIM = 0.80;  /* les voisins, un peu assombris */
constexpr double BG_DIM      = 0.32;   /* le fond de la vue : le fond d'écran assombri */
constexpr double ROW_HEIGHT  = 0.13;   /* la rangée des bureaux au-dessus de la grille */
constexpr int    ROW_GAP     = 14;     /* entre les miniatures de la rangée, et sous la barre */
constexpr double ROW_DIM     = 0.82;   /* les bureaux de la rangée autres que le courant */
constexpr double APPS_BG_DIM = 0.20;   /* le fond sous la grille */
constexpr int WHEEL_GAP_MS   = 350;    /* un bureau par geste de molette */

static double ease_out_cubic(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return 1.0 - std::pow(1.0 - t, 3.0);
}

static int64_t now_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

/* Une valeur animée de `from` à `to`. */
struct anim_t
{
    double from = 0, to = 0;
    int64_t start = 0;
    int duration  = 0;

    /* (repart de maintenant : la première image de la vue peut être longue à venir) */
    void restart()
    {
        if (duration > 0)
        {
            start = now_ms();
        }
    }

    void set(double v)
    {
        from = to = v;
        duration = 0;
    }

    void animate(double target, int ms)
    {
        from     = value();
        to       = target;
        start    = now_ms();
        duration = ms;
    }

    double progress() const
    {
        if (duration <= 0)
        {
            return 1.0;
        }

        return ease_out_cubic(double(now_ms() - start) / duration);
    }

    bool running() const
    {
        return duration > 0 && now_ms() - start < duration;
    }

    double value() const
    {
        return from + (to - from) * progress();
    }

    operator double() const
    {
        return value();
    }
};

/* ---- le flux d'un bureau : fond d'écran et fenêtres seulement -------------------- */

class desk_stream_node_t : public wf::scene::node_t
{
  public:
    wf::output_t *output;
    wf::point_t ws;
    bool windows;

    desk_stream_node_t(wf::output_t *output, wf::point_t ws, bool windows) :
        node_t(false), output(output), ws(ws), windows(windows)
    {}

    wf::geometry_t get_bounding_box() override
    {
        return output->get_relative_geometry();
    }

    std::string stringify() const override
    {
        return "korin-desk-stream " + std::to_string(ws.x) + "," + std::to_string(ws.y);
    }

    void gen_render_instances(std::vector<wf::scene::render_instance_uptr>& instances,
        wf::scene::damage_callback push_damage, wf::output_t *) override;
};

class desk_stream_instance_t : public wf::scene::render_instance_t
{
    desk_stream_node_t *self;
    std::vector<wf::scene::render_instance_uptr> instances;
    std::vector<bool> is_de;

    wf::point_t offset()
    {
        auto g   = self->output->get_relative_geometry();
        auto cws = self->output->wset()->get_current_workspace();
        return {(self->ws.x - cws.x) * g.width, (self->ws.y - cws.y) * g.height};
    }

  public:
    desk_stream_instance_t(desk_stream_node_t *self, wf::scene::damage_callback push_damage) : self(self)
    {
        auto translated = [this, push_damage] (wf::region_t damage)
        {
            damage += -offset();
            push_damage(damage);
        };

        auto& root = wf::get_core().scene();
        std::vector<wf::scene::layer> layers = {wf::scene::layer::BACKGROUND};
        if (self->windows)
        {
            /* (d'avant en arrière, comme les enfants d'un nœud : les fenêtres devant le fond) */
            layers.insert(layers.begin(), wf::scene::layer::WORKSPACE);
        }

        for (auto layer : layers)
        {
            for (auto& output_node : wf::collect_output_nodes(root->layers[(int)layer], self->output))
            {
                for (auto& ch : output_node->get_children())
                {
                    if (!ch->is_enabled())
                    {
                        continue;
                    }

                    auto view = wf::node_to_view(ch);
                    bool de   = view && (view->role == wf::VIEW_ROLE_DESKTOP_ENVIRONMENT);
                    size_t before = instances.size();
                    ch->gen_render_instances(instances, de ? push_damage : translated, self->output);
                    for (size_t i = before; i < instances.size(); i++)
                    {
                        is_de.push_back(de);
                    }
                }
            }
        }
    }

    void schedule_instructions(std::vector<wf::scene::render_instruction_t>& instructions,
        const wf::render_target_t& target, wf::region_t& damage) override
    {
        auto bbox = self->get_bounding_box();
        auto our_damage = damage & bbox;
        if (our_damage.empty())
        {
            return;
        }

        auto off = offset();
        wf::render_target_t subtarget = target.translated(off);
        our_damage += off;
        for (size_t i = 0; i < instances.size(); i++)
        {
            if (is_de[i])
            {
                our_damage -= off;
                instances[i]->schedule_instructions(instructions, target, our_damage);
                our_damage += off;
            } else
            {
                instances[i]->schedule_instructions(instructions, subtarget, our_damage);
            }
        }

        our_damage += -off;
        damage ^= bbox;
        instructions.push_back(wf::scene::render_instruction_t{
                .instance = this,
                .target   = target,
                .damage   = our_damage,
            });
    }

    void render(const wf::render_target_t& target, const wf::region_t& region) override
    {
        OpenGL::render_begin(target);
        for (auto& box : region)
        {
            target.logic_scissor(wlr_box_from_pixman_box(box));
            OpenGL::clear({0.125, 0.129, 0.137, 1.0});
        }

        OpenGL::render_end();
    }

    void presentation_feedback(wf::output_t *output) override
    {
        for (auto& ch : instances)
        {
            ch->presentation_feedback(output);
        }
    }

    void compute_visibility(wf::output_t *output, wf::region_t& visible) override
    {
        wf::scene::compute_visibility_from_list(instances, output, visible, -offset());
    }
};

void desk_stream_node_t::gen_render_instances(std::vector<wf::scene::render_instance_uptr>& instances,
    wf::scene::damage_callback push_damage, wf::output_t*)
{
    instances.push_back(std::make_unique<desk_stream_instance_t>(this, push_damage));
}

/* ---- le carrousel ---------------------------------------------------------------- */

class carousel_t;

/* Ce que le carrousel montre, calculé par le greffon à chaque image. */
struct desk_place_t
{
    wf::point_t ws;
    wf::geometry_t rect; /* coordonnées de la sortie */
    float dim;
};

class carousel_node_t : public wf::scene::node_t
{
  public:
    wf::output_t *output;
    std::function<std::vector<desk_place_t>()> layout;
    std::function<float()> background_dim;

    /* un flux et une texture par bureau ; le fond seul en plus */
    std::map<std::pair<int, int>, std::shared_ptr<desk_stream_node_t>> streams;
    std::map<std::pair<int, int>, wf::render_target_t> buffers;
    std::map<std::pair<int, int>, wf::region_t> buffer_damage;
    std::shared_ptr<desk_stream_node_t> bg_stream;
    wf::render_target_t bg_buffer;
    wf::region_t bg_damage;

    carousel_node_t(wf::output_t *output) : node_t(false), output(output)
    {
        auto [w, h] = output->wset()->get_workspace_grid_size();
        for (int i = 0; i < w; i++)
        {
            for (int j = 0; j < h; j++)
            {
                streams[{i, j}] = std::make_shared<desk_stream_node_t>(output, wf::point_t{i, j}, true);
                alloc(buffers[{i, j}]);
                buffer_damage[{i, j}] = output->get_relative_geometry();
            }
        }

        bg_stream = std::make_shared<desk_stream_node_t>(output, output->wset()->get_current_workspace(),
            false);
        alloc(bg_buffer);
        bg_damage = output->get_relative_geometry();
    }

    void alloc(wf::render_target_t& fb)
    {
        fb.geometry     = output->get_relative_geometry();
        fb.scale        = output->handle->scale;
        fb.wl_transform = WL_OUTPUT_TRANSFORM_NORMAL;
        fb.transform    = get_output_matrix_from_transform(fb.wl_transform);
        auto size = fb.framebuffer_box_from_geometry_box(fb.geometry);
        OpenGL::render_begin();
        fb.allocate(size.width, size.height);
        OpenGL::render_end();
    }

    ~carousel_node_t()
    {
        OpenGL::render_begin();
        for (auto& [_, fb] : buffers)
        {
            fb.release();
        }

        bg_buffer.release();
        OpenGL::render_end();
    }

    wf::geometry_t get_bounding_box() override
    {
        return output->get_layout_geometry();
    }

    std::string stringify() const override
    {
        return "korin-carousel " + stringify_flags();
    }

    void gen_render_instances(std::vector<wf::scene::render_instance_uptr>& instances,
        wf::scene::damage_callback push_damage, wf::output_t *) override;
};

class carousel_instance_t : public wf::scene::render_instance_t
{
    std::shared_ptr<carousel_node_t> self;
    std::map<std::pair<int, int>, std::vector<wf::scene::render_instance_uptr>> instances;
    std::vector<wf::scene::render_instance_uptr> bg_instances;
    wf::scene::damage_callback push_damage;

    wf::signal::connection_t<wf::scene::node_damage_signal> on_damage = [=] (wf::scene::node_damage_signal *ev)
    {
        push_damage(ev->region);
    };

  public:
    carousel_instance_t(carousel_node_t *node, wf::scene::damage_callback push_damage) :
        push_damage(push_damage)
    {
        self = std::dynamic_pointer_cast<carousel_node_t>(node->shared_from_this());
        node->connect(&on_damage);
        for (auto& [key, stream] : self->streams)
        {
            auto k = key;
            stream->gen_render_instances(instances[k], [this, k] (const wf::region_t& damage)
            {
                self->buffer_damage[k] |= damage;
                /* (la miniature a changé : l'écran entier est redessiné, c'est simple et
                 * le carrousel ne vit que pendant la vue) */
                this->push_damage(self->get_bounding_box());
            }, self->output);
        }

        self->bg_stream->gen_render_instances(bg_instances, [this] (const wf::region_t& damage)
        {
            self->bg_damage |= damage;
            this->push_damage(self->get_bounding_box());
        }, self->output);
    }

    void schedule_instructions(std::vector<wf::scene::render_instruction_t>& instructions,
        const wf::render_target_t& target, wf::region_t& damage) override
    {
        /* d'abord les textures des bureaux montrés, chacune par sa propre passe */
        auto places = self->layout();
        auto update = [&] (std::vector<wf::scene::render_instance_uptr>& inst, wf::render_target_t& fb,
                           wf::region_t& dmg)
        {
            if (dmg.empty())
            {
                return;
            }

            wf::scene::render_pass_params_t params;
            params.instances = &inst;
            params.damage    = dmg;
            params.reference_output = self->output;
            params.target = fb;
            wf::scene::run_render_pass(params, wf::scene::RPASS_EMIT_SIGNALS);
            dmg.clear();
        };

        for (auto& p : places)
        {
            auto k = std::make_pair(p.ws.x, p.ws.y);
            if (self->buffers.count(k))
            {
                update(instances[k], self->buffers[k], self->buffer_damage[k]);
            }
        }

        update(bg_instances, self->bg_buffer, self->bg_damage);

        instructions.push_back(wf::scene::render_instruction_t{
                .instance = this,
                .target   = target,
                .damage   = damage & self->get_bounding_box(),
            });
        damage ^= self->get_bounding_box();
    }

    static gl_geometry to_gl(wf::geometry_t r)
    {
        return gl_geometry{float(r.x), float(r.y), float(r.x + r.width), float(r.y + r.height)};
    }

    void render(const wf::render_target_t& target, const wf::region_t& region) override
    {
        auto og     = self->output->get_layout_geometry();
        auto places = self->layout();
        float bg    = self->background_dim();

        OpenGL::render_begin(target);
        for (auto& box : region)
        {
            target.logic_scissor(wlr_box_from_pixman_box(box));
            OpenGL::clear({0.125, 0.129, 0.137, 1.0});

            /* le fond : le fond d'écran, assombri */
            OpenGL::render_transformed_texture(wf::texture_t{self->bg_buffer.tex}, to_gl(og), {},
                target.get_orthographic_projection(), glm::vec4(bg, bg, bg, 1.0));

            /* les bureaux, du plus loin au plus proche du centre (le milieu par-dessus) */
            for (auto& p : places)
            {
                auto k = std::make_pair(p.ws.x, p.ws.y);
                if (!self->buffers.count(k))
                {
                    continue;
                }

                auto r = p.rect;
                r.x += og.x;
                r.y += og.y;

                /* une ombre douce sous la miniature (quelques rectangles translucides) */
                for (int s = 1; s <= 6; s++)
                {
                    wf::geometry_t sh = {r.x - s, r.y - s + 4, r.width + 2 * s, r.height + 2 * s};
                    OpenGL::render_rectangle(sh, {0, 0, 0, 0.05f * p.dim}, target.get_orthographic_projection());
                }

                OpenGL::render_transformed_texture(wf::texture_t{self->buffers[k].tex}, to_gl(r), {},
                    target.get_orthographic_projection(), glm::vec4(p.dim, p.dim, p.dim, 1.0));
            }
        }

        OpenGL::render_end();
    }

    void compute_visibility(wf::output_t*, wf::region_t&) override
    {
        /* les flux tournent hors écran : rien à retirer de la zone visible */
    }
};

void carousel_node_t::gen_render_instances(std::vector<wf::scene::render_instance_uptr>& instances,
    wf::scene::damage_callback push_damage, wf::output_t *shown_on)
{
    if (shown_on != output)
    {
        return;
    }

    instances.push_back(std::make_unique<carousel_instance_t>(this, push_damage));
}

/* ---- le greffon, une instance par écran ------------------------------------------- */

class overview_t : public wf::per_output_plugin_instance_t, public wf::keyboard_interaction_t,
    public wf::pointer_interaction_t, public wf::touch_interaction_t
{
    wf::plugin_activation_data_t grab_interface = {
        .name = "korin-overview",
        .capabilities = wf::CAPABILITY_MANAGE_COMPOSITOR,
        .cancel = [=] () { finish(); },
    };

    std::unique_ptr<wf::input_grab_t> grab;
    std::shared_ptr<carousel_node_t> node;

    bool active  = false;
    bool closing = false;
    bool apps    = false;
    bool plugin_on = false; /* activé auprès de la sortie (rendu dès le début de la fermeture) */
    wf::point_t start_ws{0, 0};
    int target = 0;     /* l'indice du bureau au centre (grille d'une rangée) */
    int64_t last_wheel = 0;

    anim_t center;      /* position du carrousel, en bureaux */
    anim_t scale;       /* taille du bureau du milieu (1 : tout l'écran) */
    anim_t cy;          /* centre vertical, en fraction de la hauteur */
    anim_t dim_all;     /* luminosité de tous les bureaux */
    anim_t row;         /* 0 : carrousel ; 1 : rangée en haut (grille des applications) */
    anim_t bg;          /* luminosité du fond */

    bool first_frame  = false;
    int anim_frames   = 0;
    bool press_inside = false;
    wf::pointf_t press_at{0, 0};

  public:
    void init() override
    {
        grab = std::make_unique<wf::input_grab_t>("korin-overview", output, this, this, this);
    }

    void fini() override
    {
        if (active)
        {
            finish();
        }
    }

    bool is_active() const
    {
        return active;
    }

    /* ---- la mise en place ---------------------------------------------------- */

    int desk_count()
    {
        auto g = output->wset()->get_workspace_grid_size();
        return g.width * g.height;
    }

    wf::point_t desk_point(int index)
    {
        auto g = output->wset()->get_workspace_grid_size();
        return {index % g.width, index / g.width};
    }

    int desk_index(wf::point_t ws)
    {
        auto g = output->wset()->get_workspace_grid_size();
        return ws.y * g.width + ws.x;
    }

    std::vector<desk_place_t> layout()
    {
        auto og = output->get_relative_geometry();
        double s   = scale;
        double c   = center;
        double w   = og.width * s, h = og.height * s;
        double gap = og.width * GAP_RATIO * std::min(1.0, (1.0 - s) / (1.0 - THUMB_SCALE));
        double y   = og.height * (double)cy - h / 2;
        double da  = dim_all;
        double r   = row;
        int n = desk_count();

        std::vector<desk_place_t> places;
        for (int i = 0; i < n; i++)
        {
            double x = og.width / 2.0 + (i - c) * (w + gap) - w / 2;
            double rx = x, ry = y, rw = w, rh = h;

            /* les voisins s'assombrissent à mesure qu'ils s'éloignent du centre */
            double off = std::min(1.0, std::abs(i - c));
            double d   = 1.0 - off * (1.0 - NEIGHBOR_DIM);

            if (r > 0)
            {
                /* vers la rangée du haut : chaque bureau glisse vers sa miniature */
                auto t = row_rect(i);
                rx = x + (t.x - x) * r;
                ry = y + (t.y - y) * r;
                rw = w + (t.width - w) * r;
                rh = h + (t.height - h) * r;
                double td = (i == target) ? 1.0 : ROW_DIM;
                d = d + (td - d) * r;
            }

            if ((rx + rw < 0) || (rx > og.width))
            {
                continue;
            }

            places.push_back({desk_point(i),
                {(int)std::round(rx), (int)std::round(ry), (int)std::round(rw), (int)std::round(rh)},
                (float)(d * da)});
        }

        /* le plus proche du centre en dernier : dessiné par-dessus */
        std::sort(places.begin(), places.end(), [&] (auto& a, auto& b)
        {
            return std::abs(desk_index(a.ws) - c) > std::abs(desk_index(b.ws) - c);
        });
        return places;
    }

    /* La miniature du bureau i dans la rangée du haut (sous la barre de menus). */
    wf::geometry_t row_rect(int i)
    {
        auto og = output->get_relative_geometry();
        auto wa = output->workarea->get_workarea();
        int n   = desk_count();
        int h   = (int)std::round(og.height * ROW_HEIGHT);
        int w   = (int)std::round(h * double(og.width) / og.height);
        int x0  = (og.width - (n * w + (n - 1) * ROW_GAP)) / 2;
        return {x0 + i * (w + ROW_GAP), wa.y + ROW_GAP, w, h};
    }

    /* Le bas de la rangée, compté depuis le haut de la zone utile (la grille commence là). */
    int row_bottom()
    {
        auto wa = output->workarea->get_workarea();
        auto t  = row_rect(0);
        return t.y + t.height - wa.y;
    }

    bool animating()
    {
        return center.running() || scale.running() || cy.running() || dim_all.running() ||
               bg.running() || row.running();
    }

    wf::effect_hook_t pre_frame = [=] ()
    {
        if (first_frame)
        {
            /* les textures des bureaux sont prêtes : l'animation commence ici */
            first_frame = false;
            for (anim_t *a : {&center, &scale, &cy, &dim_all, &bg, &row})
            {
                a->restart();
            }
        }

        if (node)
        {
            wf::scene::damage_node(node, node->get_bounding_box());
        }

        if (animating())
        {
            anim_frames++;
            output->render->schedule_redraw();
        } else if (anim_frames)
        {
            LOGD("korin-overview : animation en ", anim_frames, " images");
            anim_frames = 0;
        }

        if (!animating() && closing)
        {
            finish();
        }
    };

    /* ---- ouvrir, fermer ------------------------------------------------------ */

    bool open()
    {
        if (active)
        {
            if (closing)
            {
                /* (rouvert pendant la fermeture : repart d'où il en est) */
                if (!plugin_on && !output->activate_plugin(&grab_interface))
                {
                    return false;
                }

                plugin_on = true;
                closing = false;
                scale.animate(THUMB_SCALE, OPEN_MS);
                cy.animate(CENTER_Y, OPEN_MS);
                bg.animate(BG_DIM, OPEN_MS);
                output->render->schedule_redraw();
            }

            return true;
        }

        if (!output->activate_plugin(&grab_interface))
        {
            LOGE("korin-overview : activation refusée sur ", output->to_string());
            return false;
        }

        plugin_on = true;

        active   = true;
        closing  = false;
        apps     = false;
        start_ws = output->wset()->get_current_workspace();
        target   = desk_index(start_ws);
        center.set(target);
        scale.set(1.0);
        cy.set(0.5);
        dim_all.set(1.0);
        row.set(0.0);
        bg.set(1.0);
        scale.animate(THUMB_SCALE, OPEN_MS);
        cy.animate(CENTER_Y, OPEN_MS);
        bg.animate(BG_DIM, OPEN_MS);
        first_frame = true;

        node = std::make_shared<carousel_node_t>(output);
        node->layout = [=] () { return layout(); };
        node->background_dim = [=] () { return (float)(double)bg; };
        /* derrière la barre de menus, devant les fenêtres */
        wf::scene::add_back(wf::get_core().scene()->layers[(int)wf::scene::layer::TOP], node);

        grab->grab_input(wf::scene::layer::WORKSPACE);
        output->render->add_effect(&pre_frame, wf::OUTPUT_EFFECT_PRE);
        output->render->schedule_redraw();
        return true;
    }

    /* Ferme vers le bureau du centre (Échap : vers celui de départ). */
    void close(bool back_to_start = false)
    {
        if (!active || closing)
        {
            return;
        }

        if (back_to_start)
        {
            target = desk_index(start_ws);
        }

        closing = true;
        apps    = false;
        output->wset()->set_workspace(desk_point(target));
        /* La vue est finie pour les autres dès maintenant (évènement
         * plugin-activation-state-changed) : le dash et la grille s'en vont pendant
         * que le bureau revient à sa taille. */
        output->deactivate_plugin(&grab_interface);
        plugin_on = false;
        center.animate(target, CLOSE_MS);
        scale.animate(1.0, CLOSE_MS);
        cy.animate(0.5, CLOSE_MS);
        dim_all.animate(1.0, CLOSE_MS);
        row.animate(0.0, CLOSE_MS);
        bg.animate(1.0, CLOSE_MS);
        output->render->schedule_redraw();
    }

    void toggle()
    {
        if (active && !closing)
        {
            close();
        } else
        {
            open();
        }
    }

    void set_apps(bool on)
    {
        if (!active || closing || (on == apps))
        {
            return;
        }

        apps = on;
        row.animate(on ? 1.0 : 0.0, APPS_MS);
        bg.animate(on ? APPS_BG_DIM : BG_DIM, APPS_MS);
        output->render->schedule_redraw();
    }

    void finish()
    {
        if (!active)
        {
            return;
        }

        active  = false;
        closing = false;
        apps    = false;
        grab->ungrab_input();
        output->render->rem_effect(&pre_frame);
        if (node)
        {
            wf::scene::remove_child(node);
            node = nullptr;
        }

        if (plugin_on)
        {
            output->deactivate_plugin(&grab_interface);
            plugin_on = false;
        }

        output->render->schedule_redraw();
    }

    void scroll_to(int index)
    {
        index = std::clamp(index, 0, desk_count() - 1);
        if (index == target)
        {
            return;
        }

        target = index;
        center.animate(target, SCROLL_MS);
        output->render->schedule_redraw();
    }

    /* ---- la saisie ------------------------------------------------------------- */

    /* Le bureau sous le point (coordonnées de la sortie), et sa place. */
    std::optional<desk_place_t> desk_at(wf::pointf_t p)
    {
        auto places = layout();
        for (auto it = places.rbegin(); it != places.rend(); ++it)
        {
            if (it->rect & wf::point_t{(int)p.x, (int)p.y})
            {
                return *it;
            }
        }

        return {};
    }

    void click(wf::pointf_t p)
    {
        if (!active || closing)
        {
            return;
        }

        auto d = desk_at(p);
        if (apps)
        {
            /* (la grille couvre le reste) une miniature de la rangée : ce bureau-là */
            if (d)
            {
                target = desk_index(d->ws);
                close();
            }

            return;
        }

        if (!d)
        {
            /* un clic sur le fond : retour au bureau du centre */
            close();
            return;
        }

        int index = desk_index(d->ws);
        if (index != target)
        {
            scroll_to(index);
            return;
        }

        /* sur le bureau du milieu : la fenêtre cliquée revient devant */
        auto og  = output->get_relative_geometry();
        auto cws = output->wset()->get_current_workspace();
        double s = double(d->rect.width) / og.width;
        wf::pointf_t local = {
            (p.x - d->rect.x) / s + (d->ws.x - cws.x) * og.width,
            (p.y - d->rect.y) / s + (d->ws.y - cws.y) * og.height,
        };
        auto view = wf::find_output_view_at(output, local);
        close();
        if (view && view->is_mapped())
        {
            wf::get_core().default_wm->focus_raise_view(view);
        }
    }

    void handle_pointer_button(const wlr_pointer_button_event& ev) override
    {
        if (ev.button != BTN_LEFT)
        {
            return;
        }

        auto og = output->get_layout_geometry();
        auto c  = wf::get_core().get_cursor_position();
        wf::pointf_t p = {c.x - og.x, c.y - og.y};
        if (ev.state == WL_POINTER_BUTTON_STATE_PRESSED)
        {
            press_inside = true;
            press_at     = p;
        } else if (press_inside)
        {
            press_inside = false;
            click(press_at);
        }
    }

    void handle_pointer_axis(const wlr_pointer_axis_event& ev) override
    {
        if (!active || closing || apps || (ev.delta == 0))
        {
            return;
        }

        /* un bureau par geste : rien tant que la molette tourne sans pause */
        auto t = now_ms();
        bool new_gesture = t - last_wheel > WHEEL_GAP_MS;
        last_wheel = t;
        if (new_gesture)
        {
            scroll_to(target + (ev.delta > 0 ? 1 : -1));
        }
    }

    void handle_keyboard_key(wf::seat_t*, wlr_keyboard_key_event ev) override
    {
        if ((ev.state != WLR_KEY_PRESSED) || !active || closing || apps)
        {
            return;
        }

        switch (ev.keycode)
        {
          case KEY_LEFT:
            scroll_to(target - 1);
            break;

          case KEY_RIGHT:
            scroll_to(target + 1);
            break;

          case KEY_ENTER:
          case KEY_KPENTER:
            close();
            break;

          case KEY_ESC:
            close(true);
            break;

          default:
            break;
        }
    }

    void handle_touch_down(uint32_t, int finger_id, wf::pointf_t position) override
    {
        if (finger_id == 0)
        {
            auto og = output->get_layout_geometry();
            press_inside = true;
            press_at     = {position.x - og.x, position.y - og.y};
        }
    }

    void handle_touch_up(uint32_t, int finger_id, wf::pointf_t lift_off) override
    {
        if ((finger_id == 0) && press_inside)
        {
            press_inside = false;
            auto og = output->get_layout_geometry();
            double dx = lift_off.x - og.x - press_at.x;
            /* un glissé horizontal fait défiler ; un toucher, comme un clic */
            if (std::abs(dx) > 60)
            {
                scroll_to(target + (dx < 0 ? 1 : -1));
            } else
            {
                click(press_at);
            }
        }
    }

    /* ---- la capture d'écran (essais) --------------------------------------------- */

    std::string snapshot_path;
    wf::post_hook_t snapshot_hook = [=] (const wf::framebuffer_t& source, const wf::framebuffer_t& dest)
    {
        OpenGL::render_begin();
        GL_CALL(glBindFramebuffer(GL_READ_FRAMEBUFFER, source.fb));
        GL_CALL(glBindFramebuffer(GL_DRAW_FRAMEBUFFER, dest.fb));
        GL_CALL(glBlitFramebuffer(0, 0, source.viewport_width, source.viewport_height,
            0, 0, dest.viewport_width, dest.viewport_height, GL_COLOR_BUFFER_BIT, GL_NEAREST));
        OpenGL::render_end();
        if (!snapshot_path.empty())
        {
            image_io::write_to_file(snapshot_path, source);
            snapshot_path.clear();
            remove_snapshot.run_once([=] () { output->render->rem_post(&snapshot_hook); });
        }
    };
    wf::wl_idle_call remove_snapshot;

    void snapshot(const std::string& path)
    {
        if (!snapshot_path.empty())
        {
            return;
        }

        snapshot_path = path;
        output->render->add_post(&snapshot_hook);
        output->render->damage_whole();
        output->render->schedule_redraw();
    }
};

/* ---- le greffon global : l'IPC ------------------------------------------------- */

class overview_plugin_t : public wf::plugin_interface_t, public wf::per_output_tracker_mixin_t<overview_t>
{
    wf::shared_data::ref_ptr_t<wf::ipc::method_repository_t> ipc;

    overview_t *current()
    {
        auto out = wf::get_core().seat->get_active_output();
        if (!out || !output_instance.count(out))
        {
            return nullptr;
        }

        return output_instance[out].get();
    }

    wf::ipc::method_callback run(std::function<void(overview_t*, const nlohmann::json&)> f)
    {
        return [=] (nlohmann::json data)
        {
            auto o = current();
            if (!o)
            {
                return wf::ipc::json_error("pas d'écran actif");
            }

            f(o, data);
            nlohmann::json r = wf::ipc::json_ok();
            r["open"] = o->is_active();
            r["row_bottom"] = o->row_bottom();
            return r;
        };
    }

  public:
    void init() override
    {
        init_output_tracking();
        ipc->register_method("korin-overview/toggle", run([] (overview_t *o, auto&) { o->toggle(); }));
        ipc->register_method("korin-overview/open", run([] (overview_t *o, auto&) { o->open(); }));
        ipc->register_method("korin-overview/close", run([] (overview_t *o, auto& d)
        {
            o->close(d.contains("back") && d["back"].is_boolean() && d["back"].template get<bool>());
        }));
        ipc->register_method("korin-overview/apps", run([] (overview_t *o, auto& d)
        {
            o->set_apps(d.contains("on") && d["on"].is_boolean() && d["on"].template get<bool>());
        }));
        ipc->register_method("korin-overview/state", run([] (overview_t*, auto&) {}));
        ipc->register_method("korin-overview/snapshot", run([] (overview_t *o, auto& d)
        {
            if (d.contains("path") && d["path"].is_string())
            {
                o->snapshot(d["path"].template get<std::string>());
            }
        }));
    }

    void fini() override
    {
        for (auto m : {"toggle", "open", "close", "apps", "state", "snapshot"})
        {
            ipc->unregister_method(std::string("korin-overview/") + m);
        }

        fini_output_tracking();
    }
};
} // namespace korin

DECLARE_WAYFIRE_PLUGIN(korin::overview_plugin_t);
