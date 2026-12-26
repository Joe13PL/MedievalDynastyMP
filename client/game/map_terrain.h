// The map's own terrain on a player's screen (Terrain, docs/mapy.md): the pieces a server's map editor made (.glb without a
// skeleton, among the client files; a point (x, y, z) of the game is (x, z, y) / 100 in the file) stand in the world where
// they are, an actor with a ProceduralMeshComponent each, with collision where the server says so (water has none),
// painted with their picture on a material of the game's clothes. A few pieces a frame: the character waits in the world
// until all of them stand (client/game/adapter.cpp holds its entry), and only then may the game's own world go
// (client/game/world_hider.h), so the character never stands on nothing. Another list replaces the pieces once all of the
// new ones stand. Everything here runs on the game thread.
#pragma once
#include <windows.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "../../shared/protocol.h"
#include "game_data.h"
#include "glb.h"
#include "unreal.h"

namespace mdmp::game {

class Avatars;

class MapTerrain {
public:
    using Log = std::function<void(const std::string&)>;
    using Pieces = std::vector<std::pair<std::string, bool>>;  // asset path, solid

    // What the server wants (Terrain): these pieces, the game's world hidden or not. None: the game's own world, from the
    // next time a world is loaded when this one hid it (its ground cannot come back): the pieces then stay, or the
    // character would stand on nothing.
    void Want(Pieces pieces, bool hideGame);
    // Brush strokes on the terrain (TerrainEdit); reset: the earlier ones are gone. The pieces under them are made again,
    // a few a frame.
    void Edit(const std::vector<TerrainEdit>& strokes, bool reset);
    void SetFiles(const std::map<std::string, std::filesystem::path>& files) { files_ = files; }
    // Every frame while the character is in the world: makes what is wanted stand, pieces until a few milliseconds are
    // spent. True when nothing is still to come (it stands, or it cannot be made: told in the log).
    bool Tick(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars, const Log& log);
    // The game's own world is to be hidden in this world: a terrain that hides it stands.
    bool HidesGame() const { return hides_; }
    bool Owns(uintptr_t actor) const;  // one of the pieces' actors
    void Forget();                     // the world went, and the pieces' actors with it

private:
    struct Piece {
        std::string path;
        ObjectRef actor, mesh;
        bool solid = false;
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // where it lies
        bool stale = false;                    // strokes under it are not in its shape yet
        uint32_t dressed = 0;                  // the sections whose material is set: bit 0 the picture, 1 + a ground's number
    };
    bool Prepare(Unreal& unreal, const Log& log);
    // the piece made (its actor empty when it could not be; told in the log); counts its triangles
    Piece Make(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars, const std::filesystem::path& file,
               bool solid, const Log& log);
    bool Read(const std::filesystem::path& file, SkinnedModel* model, const Log& log);
    void Brush(SkinnedModel& model) const;  // the strokes on its vertices, and its normals again where they changed
    // the mesh's sections: the triangles of the piece's picture and of each ground painted on it
    bool Shape(Unreal& unreal, uintptr_t mesh, const SkinnedModel& model, bool solid, uint32_t* sections);
    void Dress(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars, Piece& piece, const SkinnedModel& model,
               uint32_t sections, const Log& log);
    void Reshape(Unreal& unreal, const PlayerObjects& objects, Avatars& avatars, const Log& log);  // stale pieces, a few milliseconds' worth
    GameData ground_;                              // loads the grounds' textures
    bool groundReady_ = false;
    void Stale(const TerrainEdit& stroke);
    std::vector<TerrainEdit> strokes_;
    void Remove(Unreal& unreal, std::vector<Piece>& pieces);

    Pieces wanted_;
    bool hideWanted_ = false;
    bool done_ = true;  // what is wanted stands, or cannot
    bool restart_ = false;
    std::map<std::string, std::filesystem::path> files_;
    uintptr_t world_ = 0;
    std::vector<Piece> standing_, making_;  // in this world: what stands, and the new list's pieces made so far
    Pieces standingFor_;                    // the list that stands
    bool hides_ = false;                    // the game's world is hidden in this world
    bool keptNoted_ = false;
    size_t next_ = 0;  // the next piece of wanted_ to make
    ULONGLONG started_ = 0;
    size_t triangles_ = 0;
    ULONGLONG longest_ = 0;  // the most a single piece took, the frame it held up, ms

    bool prepared_ = false, preparable_ = true;
    uintptr_t statics_ = 0, actorClass_ = 0, meshClass_ = 0, rendering_ = 0;
    Function begin_, finish_, addComponent_, section_, collide_, destroy_, import_, dynamic_, setTexture_, setScalar_, clear_;
};

}  // namespace mdmp::game
