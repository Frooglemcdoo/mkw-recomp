// 1.8.0 title page. Game panes own all rendering. The present callback owns the
// runtime settings recorder and hands text to the guest UI thread by value.
#include "graphics_rows.hpp"
#include <array>
#include <chrono>
#include "quit_wordmark.h"
#include "dialog_art.h"
#include <atomic>
#include <cstddef>
#include <cstring>
#include <codecvt>
#include <locale>
using namespace native_options;
namespace {
using Address = uint64_t;
constexpr int visible_rows = 5, count = 3 + 2 * visible_rows;
constexpr unsigned open_request = 0x4750;
using Lines = std::array<std::string, count>;
const MkwPluginApi *api;
Address base, title, panel, original_group;
bool saved_visible;
struct Text { Address object, setter; };
std::array<Text, count> panes;
Lines last, next;
std::mutex view_lock;
enum class Page { closed, options, settings, mapping, confirm_quit, home_cancel, home_confirm, quitting };
std::atomic<Page> page{Page::closed};
GraphicsRows model;
constexpr std::array<const char*,7> categories={"Graphics","Sound","Controls","General","Advanced","Hacks","Quit Game"};
int category, selected, note_page, binding_column;
bool confirming_reset, capturing;
struct Preview { int tab; std::string id, original, value; };
std::optional<Preview> preview;

// Measure each word at the menu font size. Scale present pixels into layout
// units and reserve room for the heavier native typeface.
std::vector<std::string> wrap(const MkwOverlay *o,const std::string &input,float columns) {
    std::vector<std::string> lines;
    std::string line,word;
    auto fits=[&](const std::string &s) {
        if (!o->text_size || o->line_height<=0) return s.size()<=columns;
        float w=0,h=0;
        o->text_size(s.c_str(),&w,&h);
        return w<=columns*o->line_height*.48f;
    };
    auto flush=[&](){ lines.push_back(line); line.clear(); };
    auto append=[&]() {
        if(word.empty()) return;
        auto combined=line.empty()?word:line+" "+word;
        if(fits(combined)) { line=std::move(combined); word.clear(); return; }
        if(!line.empty()) flush();
        if(fits(word)) { line=word; word.clear(); return; }
        for (size_t i=0;i<word.size();) {
            size_t end=i+1;
            while(end<word.size() && (static_cast<unsigned char>(word[end])&0xc0)==0x80) ++end;
            auto glyph=word.substr(i,end-i);
            if(!line.empty() && !fits(line+glyph)) flush();
            line+=glyph; i=end;
        }
        word.clear();
    };
    for (char ch:input) {
        if(ch==' ' || ch=='\n' || ch=='\t') { append(); if(ch=='\n') flush(); }
        else word+=ch;
    }
    append();
    if(!line.empty() || lines.empty()) flush();
    return lines;
}
std::string join_lines(const std::vector<std::string> &lines,size_t first,size_t limit) {
    std::string out;
    for(size_t i=first;i<lines.size() && i-first<limit;++i) {
        if(i>first) out+="\n";
        out+=lines[i];
    }
    return out;
}
uint64_t previous;
bool armed;
float refresh_in, repeat_in;
std::atomic<bool> reset_input{true};
template<class T> T &field(Address p, size_t offset) {
    return *reinterpret_cast<T *>(static_cast<uintptr_t>(p + offset));
}
std::string name_at(int i) {
    if (!i) return "T_PCHeading";
    if (i == count-2) return "T_PCNote";
    if (i == count-1) return "T_PCHelp";
    return std::string((i%2) ? "T_PCLabel":"T_PCValue") + std::to_string((i-1)/2);
}
void visible(Address object, bool on) {
    auto &flags = field<uint8_t>(object, 0x58);
    flags = static_cast<uint8_t>((flags & ~1u) | unsigned(on));
}
void publish(Lines labels) {
    std::lock_guard lock(view_lock);
    next = std::move(labels);
}
void options(int focus=0) {
    Lines labels{};
    labels[0] = "Options";
    int start=std::max(0,focus-visible_rows+1);
    for(int i=start;i<std::min(start+visible_rows,int(categories.size()));++i)
        labels[1+2*(i-start)]=std::string(i==focus?">  ":"")+categories[i];
    labels[count-2]=std::to_string(focus+1)+" / "+std::to_string(categories.size());
    labels.back() = "A   Open                 B   Back";
    publish(std::move(labels));
}
// Title ticks and pad reads run independently of the present callback.
Address homeObject;

std::atomic<int64_t> homeTick{0}, hintFrame{0};
std::atomic<bool> selectHeld{false}, homeRequested{false};
int64_t nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}
bool recent(int64_t stamp, int64_t now) { return stamp && now-stamp < 200; }
// This modal belongs to the title shortcut. Its input and drawing are independent
// of the guest layout used by the Options pages.
uint64_t modalPrevious=0;
bool modalReleased=false;
void homeHint(const MkwOverlay *, void *);
void drawQuitConfirmation(const MkwOverlay *o, bool confirm) {
    using namespace dialog_art;
    static std::array<uint32_t,2> textures{};
    uint32_t &texture=textures[confirm?0:1];
    if (!texture) {
        const auto *palette=confirm?confirmPalette:cancelPalette;
        const auto *runs=confirm?confirmRuns:cancelRuns;
        const size_t count=confirm?std::size(confirmRuns):std::size(cancelRuns);
        std::vector<uint32_t> pixels;
        pixels.reserve(width*height);
        for (size_t i=0;i<count;++i) {
            uint32_t rgba;
            std::memcpy(&rgba,palette+4*(runs[i]&255),4);
            pixels.insert(pixels.end(),runs[i]>>8,rgba);
        }
        texture=api->texture_create(width,height,reinterpret_cast<const uint8_t*>(pixels.data()),4*width,0);
    }
    o->rect(0,0,o->width,o->height,0x10131880,0);
    if (!texture) return;
    const float scale=std::min(o->width/4320.f,o->height/2430.f);
    const float x=(o->width-width*scale)*.5f,y=(o->height-height*scale)*.5f;
    const float r=x+width*scale,b=y+height*scale;
    const MkwDrawVert vertices[]={{x,y,0,0,~0u},{r,y,1,0,~0u},{r,b,1,1,~0u},{x,b,0,1,~0u}};
    const uint16_t indices[]={0,1,2,0,2,3};
    const MkwDrawCmd command={{x,y,r,b},texture,0,0,6};
    const MkwDrawList list={vertices,indices,&command,4,6,1};
    o->triangles(&list,1);
}
void homeModalInput(const MkwOverlay *o,bool confirm) {
    if (!(o->flags&MKW_OV_INPUT)) return;
    auto bit=[](unsigned b){return uint64_t(1)<<b;};
    uint64_t held=o->pad?o->pad->buttons:0;
    if (o->pad && o->pad->lx < -16000) held|=bit(MKW_PAD_LEFT);
    if (o->pad && o->pad->lx > 16000) held|=bit(MKW_PAD_RIGHT);
    for (auto key : {std::pair<int,unsigned>{40,MKW_PAD_A},{41,MKW_PAD_B},{80,MKW_PAD_LEFT},{79,MKW_PAD_RIGHT}})
        if (api->key_state(key.first)) held|=bit(key.second);
    held &= bit(MKW_PAD_A)|bit(MKW_PAD_B)|bit(MKW_PAD_LEFT)|bit(MKW_PAD_RIGHT)|bit(MKW_PAD_MINUS);
    if (!held) modalReleased=true;
    const auto press=modalReleased?held&~modalPrevious:0;
    modalPrevious=held;
    if ((press&bit(MKW_PAD_B)) || ((press&bit(MKW_PAD_A))&&!confirm)) {
        api->overlay_capture(homeHint,0);
        page.store(Page::closed);
    } else if (press&bit(MKW_PAD_A)) {
        page.store(Page::quitting);
        api->quit();
    } else if (press&bit(MKW_PAD_LEFT)) page.store(Page::home_confirm);
    else if (press&bit(MKW_PAD_RIGHT)) page.store(Page::home_cancel);
}
void homeHint(const MkwOverlay *o, void *) {
    const auto now=nowMs();
    const auto current=page.load();
    if (current==Page::home_confirm || current==Page::home_cancel) {
        hintFrame=0;
        if (!(o->flags&MKW_OV_MENU)) {
            drawQuitConfirmation(o,current==Page::home_confirm);
            homeModalInput(o,current==Page::home_confirm);
        }
        return;
    }
    if (current!=Page::closed || (o->flags&MKW_OV_MENU) || !recent(homeTick.load(),now)) {
        homeRequested=false;
        hintFrame=0;
        return;
    }
    if (homeRequested.exchange(false) && api->overlay_capture(homeHint,MKW_CAPTURE_INPUT)) {
        modalReleased=false;
        modalPrevious=0;
        hintFrame=0;
        page.store(Page::home_cancel);
        drawQuitConfirmation(o,false);
        return;
    }
    // Free Roam is anchored at the lower right. Use the native 16:9 layout scale
    // and measured right/bottom offsets so UI font scaling cannot move this row.
    const float scale=std::min(o->height/2878.f,o->width/5118.f);
    const float height=76.f*scale;
    const float width=height*quit_wordmark::width/quit_wordmark::height;
    const float x=o->width-(766.f+54.f)*scale-width, y=o->height-137.f*scale;
    // Composite the hint first so the icon, letters and shadow share one quad.
    // Transparent padding keeps edge texels clear at fractional display scales.
    constexpr int pad=8, left=304, shadow=13;
    constexpr int tw=left+quit_wordmark::width+shadow+pad, th=quit_wordmark::height+shadow+2*pad+12;
    constexpr int top=pad+12;
    static uint32_t texture=0;
    if (!texture) {
        std::vector<uint8_t> pixels(4*tw*th,0);
        const float texels=quit_wordmark::height/76.f;
        auto capsule=[](float px,float py,float w,float h) {
            float r=h*.5f;
            float dx=px-std::clamp(px,r,w-r),dy=py-r;
            return std::clamp(r+.5f-std::sqrt(dx*dx+dy*dy),0.f,1.f);
        };
        auto glyph=[](int gx,int gy) -> float {
            if (gx<0 || gx>=quit_wordmark::width || gy<0 || gy>=quit_wordmark::height) return 0;
            return quit_wordmark::coverage[gy*quit_wordmark::width+gx]/255.f;
        };
        for (int j=pad;j<th-pad;++j) for (int i=pad;i<tw-pad;++i) {
            float alpha=0,gray=0;
            auto over=[&](float coverage,float value) {
                gray=value*coverage+gray*(1-coverage);
                alpha=coverage+alpha*(1-coverage);
            };
            const float px=(i+.5f-left)/texels+156, py=(j+.5f-top)/texels+5;
            over(capsule(px,py,121,79)*(72.f/255),0);
            over(capsule(px-5,py-5,111,67),245);
            over(capsule(px-35,py-33,51,11),119);
            over(glyph(i-left-shadow,j-top-shadow)*(105.f/255),0);
            over(glyph(i-left,j-top),255);
            auto* dst=&pixels[4*(j*tw+i)];
            if (alpha>0) {
                dst[0]=dst[1]=dst[2]=uint8_t(std::clamp(gray/alpha,0.f,255.f)+.5f);
                dst[3]=uint8_t(std::min(alpha,1.f)*255+.5f);
            }
        }
        texture=api->texture_create(tw,th,pixels.data(),4*tw,0);
        if (!texture) return;
    }
    const float pitch=height/quit_wordmark::height;
    const float x0=x-left*pitch,y0=y-top*pitch,x1=x0+tw*pitch,y1=y0+th*pitch;
    const MkwDrawVert verts[]={{x0,y0,0,0,0xffffffff},{x1,y0,1,0,0xffffffff},
                               {x1,y1,1,1,0xffffffff},{x0,y1,0,1,0xffffffff}};
    const uint16_t indices[]={0,1,2,0,2,3};
    const MkwDrawCmd cmd={{x0,y0,x1,y1},texture,0,0,6};
    const MkwDrawList list={verts,indices,&cmd,4,6,1};
    o->triangles(&list,1);
    hintFrame=now;
}
void homeInput(MkwPad *pad, void *) {
    if (pad->player!=0) return;
    constexpr auto minus=uint64_t(1)<<MKW_PAD_MINUS;
    const bool down=(pad->buttons&minus)!=0;
    const bool wasDown=selectHeld.exchange(down);
    if (!down || page.load()!=Page::closed || !recent(hintFrame.load(),nowMs())) return;
    if (pad->buttons&(uint64_t(1)<<MKW_PAD_PLUS)) return;
    pad->buttons &= ~minus;
    if (!wasDown) homeRequested=true;
}
void buttons(const MkwOverlay *o, void *) {
    if (!(o->flags & MKW_OV_INPUT)) return;
    if (reset_input.exchange(false)) { previous=0; armed=false; preview.reset(); note_page=category=binding_column=0; confirming_reset=capturing=false; }
    uint64_t held = o->pad ? o->pad->buttons : 0;
    auto bit = [](unsigned n){ return uint64_t(1) << n; };
    if (o->pad) {
        if (o->pad->ly > 16000) held |= bit(MKW_PAD_UP);
        if (o->pad->ly < -16000) held |= bit(MKW_PAD_DOWN);
        if (o->pad->lx < -16000) held |= bit(MKW_PAD_LEFT);
        if (o->pad->lx > 16000) held |= bit(MKW_PAD_RIGHT);
    }
    // USB HID usages match the input event ABI, including on keyboard-only systems.
    for (auto key : {std::pair<int,unsigned>{40,MKW_PAD_A},{41,MKW_PAD_B},{79,MKW_PAD_RIGHT},
                     {80,MKW_PAD_LEFT},{81,MKW_PAD_DOWN},{82,MKW_PAD_UP},{27,MKW_PAD_X},{20,MKW_PAD_L},{8,MKW_PAD_R}})
        if (api->key_state(key.first)) held |= bit(key.second);
    const uint64_t keys = held & (bit(MKW_PAD_X)|bit(MKW_PAD_L)|bit(MKW_PAD_R)|bit(MKW_PAD_A)|bit(MKW_PAD_B)|bit(MKW_PAD_UP)|bit(MKW_PAD_DOWN)|bit(MKW_PAD_LEFT)|bit(MKW_PAD_RIGHT));
    if (!keys) armed = true;
    uint64_t pressed = armed ? keys & ~previous : 0;
    constexpr uint64_t arrows = uint64_t(15) << MKW_PAD_LEFT;
    if (armed && keys && !(keys & ~arrows) && keys==previous) {
        repeat_in -= o->dt;
        if (repeat_in<=0) { pressed |= keys; repeat_in=.10f; }
    } else repeat_in=.38f;
    previous = keys;
    auto current = page.load();
    if (current == Page::closed || current == Page::quitting) return;
    if (current == Page::confirm_quit) {
        if (pressed & bit(MKW_PAD_B)) {
            options(category);
            page.store(Page::options);
        } else if (pressed & bit(MKW_PAD_A)) {
            page.store(Page::quitting);
            api->quit();
        }
        return;
    }
    if(capturing) {
        if(!model.refresh(*api,category)) return;
        auto rows=model.snapshot();
        if(std::any_of(rows.begin(),rows.end(),[](const GraphicsRow &r){return r.flags&MKW_SETF_CAPTURE;})) return;
        capturing=false; armed=false; pressed=0; refresh_in=0;
    }
    bool ok=true;
    if(confirming_reset) {
        if(!(pressed & (bit(MKW_PAD_A)|bit(MKW_PAD_B)))) return;
        if(pressed & bit(MKW_PAD_A)) ok=api->settings_confirm_reset()==0;
        confirming_reset=false; pressed=0; refresh_in=0;
    }
    if (pressed & bit(MKW_PAD_B)) {
        if (preview) { preview.reset(); refresh_in=0; return; }
        if (current == Page::mapping) {
            current=Page::settings;
            page.store(current);
            selected=note_page=binding_column=0;
            refresh_in=0;
            pressed=0;
        } else {
        if (current == Page::options) {
            page.store(Page::closed);
            // The guest tick restores visibility before giving the pad back.
        } else {
            options(category);
            page.store(Page::options);
        }
        return;
        }
    }
    if (current == Page::options) {
        int delta = int(bool(pressed&bit(MKW_PAD_DOWN)))-int(bool(pressed&bit(MKW_PAD_UP)));
        if(delta) {category=std::clamp(category+delta,0,int(categories.size())-1); options(category);}
        if (!(pressed & bit(MKW_PAD_A))) return;
        if (category == int(categories.size())-1) {
            Lines labels{};
            labels[0]="Quit Game";
            labels[1]="Quit to desktop?";
            labels.back()="A   Quit Game      B   Cancel";
            publish(std::move(labels));
            page.store(Page::confirm_quit);
            return;
        }
        binding_column=note_page=0;
        current=Page::settings;
        page.store(current);
        selected = 0;
        pressed = 0;
        refresh_in = 0;
    }
    refresh_in -= o->dt;
    if (!pressed && refresh_in>0) return;
    refresh_in=.25f;
    ok = model.refresh(*api,category) && ok;
    auto rows = model.snapshot();
    if (category == 2) {
        // The bindings help paragraph is emitted directly before the column header in every language.
        const auto header = std::find_if(rows.begin(), rows.end(), [](const GraphicsRow &row) {
            return row.id == "##bind_header";
        });
        if (header != rows.end() && header != rows.begin() && (header - 1)->kind == MKW_SET_TEXT)
            rows.erase(header - 1);
    }
    rows.erase(std::remove_if(rows.begin(), rows.end(), [](const GraphicsRow &r){
        return r.kind == MKW_SET_GROUP || (r.label.empty() && r.display.empty());
    }), rows.end());
    if(category==2) {
        const bool mapping=current==Page::mapping;
        rows.erase(std::remove_if(rows.begin(),rows.end(),[mapping](const GraphicsRow &r){
            const bool assignment=r.kind==MKW_SET_BIND || r.id=="##binds_reset" ||
                r.id=="MKW_WHEEL_PADDLE_RIGHT_ACTION" || r.id=="MKW_WHEEL_PADDLE_LEFT_ACTION" ||
                r.id=="MKW_WHEEL_CLUTCH";
            return r.id=="##bind_header" || assignment!=mapping;
        }),rows.end());
        if(!mapping) {
            GraphicsRow entry{};
            entry.kind=MKW_SET_BUTTON;
            entry.id="##map_controller";
            entry.label="Map Controller";
            entry.description="Open button, movement and camera assignments.";
            rows.insert(rows.begin(),std::move(entry));
        }
    }
    Lines labels{};
    labels[0] = current==Page::mapping ? "Map Controller" : categories[category];
    if (!rows.empty()) {
        int delta = int(bool(pressed & bit(MKW_PAD_DOWN))) - int(bool(pressed & bit(MKW_PAD_UP)));
        selected = std::clamp(selected+delta, 0, int(rows.size())-1);
        if (rows[selected].id == "##map_controller" && (pressed & bit(MKW_PAD_A))) {
            page.store(Page::mapping);
            selected = note_page = 0;
            binding_column = 2;
            preview.reset();
            refresh_in = 0;
            armed = false;
            return;
        }
        auto &r = rows[selected];
        int direction = int(bool(pressed & bit(MKW_PAD_RIGHT))) - int(bool(pressed & bit(MKW_PAD_LEFT)));
        if(delta) { preview.reset(); note_page=0; }
        if(preview && (preview->tab!=r.tab || preview->id!=r.id || preview->original!=r.value || (r.flags&MKW_SETF_DISABLED)))
            preview.reset();
        bool chooser=r.kind==MKW_SET_CHOICE || r.kind==MKW_SET_TOGGLE || r.kind==MKW_SET_SLIDER;
        if(r.kind==MKW_SET_BIND) {
            if(direction) {
                int col=binding_column+direction;
                while(col>=0 && col<3 && !r.enabled[col]) col+=direction;
                if(col>=0 && col<3) binding_column=col;
            }
            if(!r.enabled[binding_column]) for(int i=0;i<3;++i) if(r.enabled[i]) {binding_column=i;break;}
            if(r.enabled[binding_column] && (pressed & (bit(MKW_PAD_A)|bit(MKW_PAD_X)))) {
                bool capture=(pressed&bit(MKW_PAD_A))!=0;
                auto command=std::string(capture?"capture:":"clear:")+std::to_string(binding_column);
                ok=api->settings_set(r.tab,r.id.c_str(),command.c_str())==0;
                if(ok && capture) {
                    capturing=true;
                    labels[1]=r.label;
                    labels[count-2]="Press the new key or controller button.";
                    publish(std::move(labels));return;
                }
            }
        } else if(r.id=="##reset" && !(r.flags&MKW_SETF_DISABLED) && (pressed&bit(MKW_PAD_A))) {
            confirming_reset=true;
            labels[1]="Reset all settings to defaults?";
            labels.back()="A   Reset all settings      B   Cancel";
            publish(std::move(labels));return;
        } else if(chooser && !(r.flags&MKW_SETF_DISABLED)) {
            auto display=r;
            auto show=[&](const std::string &value) {
                display.value=value;
                if(r.kind==MKW_SET_CHOICE) {
                    auto found=std::find(r.choices.begin(),r.choices.end(),value);
                    if(found==r.choices.end()) return;
                    display.current=int(found-r.choices.begin());
                    display.display=r.names[display.current];
                } else if(r.kind==MKW_SET_TOGGLE) display.display=value=="1"?"On":"Off";
                else { display.number=value.empty()?r.low-1:std::stod(value); display.display=value.empty()?"Auto":value; }
            };
            if(preview) show(preview->value);
            if(direction) {
                auto value=display.change(direction);
                if(value && *value!=r.value) { preview=Preview{r.tab,r.id,r.value,*value}; show(*value); }
                else { preview.reset(); display=r; }
            }
            if(pressed & bit(MKW_PAD_A)) {
                auto value=preview ? std::optional<std::string>(preview->value) : display.change(0);
                if(value && *value!=r.value) {
                    ok=api->settings_set(r.tab,r.id.c_str(),value->c_str())==0;
                    if(ok) show(*value);
                }
                preview.reset();
            }
            r.display=display.display;
        } else if((pressed & bit(MKW_PAD_A)) && model.edit(r.tab,r.id,0)) ok=model.refresh(*api,category) && ok;
        int start = selected / visible_rows * visible_rows;
        std::string overflow;
        for (int i = start; i < std::min(start+visible_rows,int(rows.size())); ++i) {
            auto &item = rows[i];
            int slot = 1 + 2*(i-start);
            auto left=wrap(o,(i == selected ? ">  " : "") + item.label,36);
            std::string value=item.display;
            if(item.kind==MKW_SET_BIND) {
                static const char *slots[]={"Key 1","Key 2","Pad"};
                int col=i==selected ? binding_column : (item.enabled[0]?0:2);
                value=std::string(slots[col])+"   "+(item.cells[col].empty()?"—":item.cells[col]);
            }
            auto right=wrap(o,value,36);
            labels[slot] = join_lines(left,0,2);
            labels[slot+1] = join_lines(right,0,2);
            if(i==selected && (left.size()>2 || right.size()>2)) overflow=item.label+"  "+item.display+"\n";
        }
        labels[count-2] = r.note.empty() ? r.description : r.note;
        if ((r.flags & MKW_SETF_DISABLED) && r.note.empty()) labels[count-2] = "Unavailable with the current settings.";
        if ((r.flags & MKW_SETF_RESTART) && !(r.flags & MKW_SETF_DISABLED) && r.note.empty()) labels[count-2] = "Takes effect after restarting.";
        auto details=wrap(o,overflow+labels[count-2],82);
        int pages=std::max(1,(int(details.size())+3)/4);
        note_page=std::clamp(note_page+int(bool(pressed&bit(MKW_PAD_R)))-int(bool(pressed&bit(MKW_PAD_L))),0,pages-1);
        labels[count-2]=join_lines(details,note_page*4,4);
        labels.back() = std::string(preview ? "A   Apply      B   Cancel" : "Left / Right   Choose      A   Select      B   Back");
        if(r.id=="##map_controller") labels.back()="A   Open      B   Back";
        if(r.kind==MKW_SET_BIND) labels.back()="Left / Right   Slot      A   Bind      X   Clear      B   Back";
        if(pages>1) labels.back()+="      L / R   Details "+std::to_string(note_page+1)+"/"+std::to_string(pages);
        labels.back() += "      " + std::to_string(selected+1) + " / " + std::to_string(rows.size());
    }
    if (!ok) labels[count-2] = "The runtime could not read or apply this setting.";
    if (auto error = api->settings_status()) labels[count-2] = error;
    publish(std::move(labels));
}
bool bound, showing;
void close_page() {
    page.store(Page::closed);
    if (showing) {
        visible(panel,false);
        visible(original_group,saved_visible);
        showing = false;
        api->overlay_show(buttons,0);
    }
}
Address child(Address parent, const std::string &name) {
    if (!parent) return 0;
    Address end=parent+0x20, link=field<Address>(parent,0x28);
    for (unsigned n=0; link && link!=end && n<256; ++n,link=field<Address>(link,8)) {
        Address object=link-8;
        if (!std::strncmp(reinterpret_cast<char *>(object+0xb0),name.c_str(),24)) return object;
    }
    return 0;
}
void resolve_panes(MkwCpu *c, Address object) {
    bound = false; title = object; panel = original_group = 0; last = {};
    // Title initialization binds T_StickerGet_00 at +0x1008. Resolve the native
    // TextBox method once, then walk the engine's Pane child list as FindPane does.
    Address h=field<Address>(title,0x1008);
    if (h) {
        c->sp-=16;
        field<Address>(c->sp,0)=field<Address>(base,0x36d6488)+0x10;
        field<uint32_t>(c->sp,8)=0x46;
        api->call(c,field<Address>(field<Address>(h,0),0x20),2,h,c->sp);
        c->sp+=16;
        Address sample=field<Address>(h,8), methods=field<Address>(h,16);
        if (sample && methods) {
            Address root=sample;
            for (unsigned i=0;root && i<20;++i,root=field<Address>(root,0x18)) {
                panel=child(root,"N_PCGraphics");
                if (panel) break;
            }
            original_group=child(root,"N_All_00");
            bound=panel && original_group;
            for (int i=0;bound && i<count;++i) {
                Address p=child(panel,name_at(i));
                bound=p && field<Address>(p,0)==field<Address>(sample,0);
                if (bound) panes[i]={p,field<Address>(methods,0x478)};
            }
        }
    }
    api->log("Graphics title panes %s",bound ? "bound":"unavailable");
}
void tick(MkwCpu *c) {
    Address object = c->x[0];
    Address result = api->call_original(c);
    if (field<Address>(object,0)==base+0x362a988) {
        auto &request = field<uint32_t>(object,0x11e0);
        if (homeObject!=object) {
            homeObject=object;
            homeRequested=false;
            api->overlay_show(homeHint,1);
        }
        homeTick=nowMs();
        if (request==open_request) {
            request=0;
            if (!showing && page.load()==Page::closed) resolve_panes(c,object);
            if (!showing && bound && page.load()==Page::closed) {
                reset_input.store(true);
                options(); page.store(Page::options);
                api->overlay_show(buttons,1);
                if (api->overlay_capture(buttons,MKW_CAPTURE_INPUT)) {
                    saved_visible = (field<uint8_t>(original_group,0x58)&1)!=0;
                    visible(original_group,false); visible(panel,true);
                    showing=true;
                } else {
                    page.store(Page::closed); api->overlay_show(buttons,0);
                }
            }
        }
        if (showing && page.load() == Page::closed) {
            close_page();
            {
                Address cog=field<Address>(field<Address>(title,0x10d0),24);
                api->call(c,base+0xbde300,2,title+0x7b8,Address{1});
                api->call(c,base+0x7fc560,5,title+0x7b8,cog+0x1b8,Address{1},Address{1},Address{1});
            }
        }
        if (showing) {
            Lines text;
            { std::lock_guard lock(view_lock); text=next; }
            for (int i=0;i<count;++i) if (last[i] != text[i]) {
                std::u16string value;
                try { value=std::wstring_convert<std::codecvt_utf8_utf16<char16_t>,char16_t>{}.from_bytes(text[i]); }
                catch (const std::range_error &) { value=u"?"; }
                if (value.size()>2047) value.resize(2047);
                auto bytes=((value.size()+1)*2+15)&~size_t(15);
                c->sp-=bytes;
                std::memcpy(mkw_guest_ptr(c->sp),value.c_str(),(value.size()+1)*2);
                api->call(c,panes[i].setter,3,panes[i].object,UINT64_MAX,c->sp);
                c->sp+=bytes;
                last[i]=text[i];
            }
        }
    }
    c->x[0]=result;
}
void dispose(MkwCpu *c) {
    if (c->x[0]==homeObject) {
        homeObject=0; homeTick=0; hintFrame=0; homeRequested=false;
        api->overlay_show(homeHint,0);
        if (page.load()==Page::home_confirm || page.load()==Page::home_cancel) page.store(Page::closed);
    }
    if (c->x[0]==title) { close_page(); bound=false; title=0; last={}; }
    api->call_original(c);
}
void loaded(void *) {
    base=api->module_base("main");
    if (!base) return;
    // Title vtable +0x10 and +0x18 destroy the object. The preceding two
    // slots are ordinary type queries and may run throughout menu navigation.
    for (auto p : {std::pair<Address,MkwGuestFn>{0x4fa3b0,tick},{0x24ff840,tick},{0xbd1b10,dispose},{0xbd1ae0,dispose}})
        if (!api->override_address(base+p.first,p.second)) api->log("Graphics hook unavailable: %llx",(unsigned long long)p.first);
}
}
MKW_PLUGIN_EXPORT int mkw_plugin_init(const MkwPluginApi *a,uint32_t version,const char **message) {
    if (version<6 || a->size<offsetof(MkwPluginApi,settings_status)+sizeof(a->settings_status) || !a->game_version || std::strcmp(a->game_version,"1.8.0")) {
        *message="Native Graphics requires Mario Kart World 1.8.0 and plugin API 6."; return 1;
    }
    api=a;
    if (!api->overlay_set(buttons,nullptr)) return 1;
    if (!api->overlay_set(homeHint,nullptr) || !api->input_filter(homeInput,nullptr)) return 1;
    api->on_game_loaded(loaded,nullptr);
    return 0;
}
