// The objects Wallpaper Engine's scripts work with: layers, effects, animations, the scene and
// engine.animate. It follows the types in Wallpaper Engine's lib.sceneScript.d.ts. `native` is
// SceneBridge.cpp, which knows layers by their scene id; this file turns those ids into one lasting
// object each, so scripts can compare layers and keep values of their own on them.
(function (native) {
  'use strict';

  const DEGREES = 180 / Math.PI;

  // ---- Constants --------------------------------------------------------------------------------------

  const constants = {
    MediaPlaybackEvent: { PLAYBACK_STOPPED: 0, PLAYBACK_PLAYING: 1, PLAYBACK_PAUSED: 2 },
    MediaPropertiesEvent: {
      CONTENT_TYPE_UNKNOWN: '', CONTENT_TYPE_MUSIC: 'music', CONTENT_TYPE_VIDEO: 'video', CONTENT_TYPE_IMAGE: 'image',
    },
    AnimationEvent: { LIFECYCLE_ENTER: 'enter', LIFECYCLE_EXIT: 'exit' },
    CameraEvent: {
      TYPE_PATH_STARTED: 'pathstarted', TYPE_PATH_COMPLETED: 'pathcompleted',
      TYPE_ALL_PATHS_COMPLETED: 'allpathscompleted',
      TYPE_CAMERA_ACTIVATED: 'cameraactivated', TYPE_CAMERA_DEACTIVATED: 'cameradeactivated',
    },
    IMaterial: {
      BLEND_NORMAL: 'normal', BLEND_TRANSLUCENT: 'translucent', BLEND_ADDITIVE: 'additive',
      BLEND_ALPHA_TO_COVERAGE: 'alphatocoverage', BLEND_SCREEN: 'screen', BLEND_MULTIPLY: 'multiply',
      BLEND_SUBTRACTIVE: 'subtractive', BLEND_EXCLUSION: 'exclusion', BLEND_LIGHTEN: 'lighten',
      BLEND_DARKEN: 'darken', BLEND_MODULATE_2X: 'modulate2x', BLEND_NEGATIVE_TINT: 'negativetint',
      BLEND_INVERSE_MULTIPLY: 'inversemultiply', BLEND_MODULATED_ADDITIVE: 'modulatedadditive',
      COLOR_WRITE_DISABLED: 'disabled', COLOR_WRITE_ENABLED: 'enabled',
      DEPTH_TEST_DISABLED: 'disabled', DEPTH_TEST_ENABLED: 'enabled',
      DEPTH_WRITE_DISABLED: 'disabled', DEPTH_WRITE_ENABLED: 'enabled',
      CULL_NORMAL: 'normal', CULL_NO_CULL: 'nocull',
    },
    IEngineAnimationOptions: {
      EASING_LINEAR: 'linear', EASING_EASE_IN: 'easeIn', EASING_EASE_OUT: 'easeOut', EASING_EASE_IN_OUT: 'easeInOut',
    },
    IAnimationLayer: { REQUEST_POLICY_QUEUE: 'queue', REQUEST_POLICY_FORCE: 'force' },
    ISoundLayer: { PLAYBACK_LOOP: 'loop', PLAYBACK_RANDOM: 'random', PLAYBACK_SINGLE: 'single' },
    ITextLayer: {
      DEPTH_TEST_DISABLED: 'disabled', DEPTH_TEST_ENABLED: 'enabled',
      HORIZONTAL_ALIGN_LEFT: 'left', HORIZONTAL_ALIGN_CENTER: 'center', HORIZONTAL_ALIGN_RIGHT: 'right',
      VERTICAL_ALIGN_CENTER: 'center', VERTICAL_ALIGN_TOP: 'top', VERTICAL_ALIGN_BOTTOM: 'bottom',
      ANCHOR_NONE: 'none', ANCHOR_CENTER: 'center', ANCHOR_TOP: 'top', ANCHOR_TOP_RIGHT: 'topright',
      ANCHOR_RIGHT: 'right', ANCHOR_BOTTOM_RIGHT: 'bottomright', ANCHOR_BOTTOM: 'bottom',
      ANCHOR_BOTTOM_LEFT: 'bottomleft', ANCHOR_LEFT: 'left', ANCHOR_TOP_LEFT: 'topleft',
    },
    IImageLayer: {
      ALIGN_CENTER: 'center', ALIGN_TOP: 'top', ALIGN_TOP_RIGHT: 'topright', ALIGN_RIGHT: 'right',
      ALIGN_BOTTOM_RIGHT: 'bottomright', ALIGN_BOTTOM: 'bottom', ALIGN_BOTTOM_LEFT: 'bottomleft',
      ALIGN_LEFT: 'left', ALIGN_TOP_LEFT: 'topleft',
    },
    ICamera: { QUEUE_RANDOM: 'random', QUEUE_SEQUENTIAL: 'sequential' },
    ILightLayer: { TYPE_POINT: 'lpoint', TYPE_SPOT: 'lspot', TYPE_TUBE: 'ltube', TYPE_DIRECTIONAL: 'ldirectional' },
    IScene: { BEFORE: 'before', AFTER: 'after' },
  };
  for (const [name, values] of Object.entries(constants)) globalThis[name] = Object.freeze(values);

  // ---- Properties -------------------------------------------------------------------------------------

  const words = (text) => text.trim().split(/\s+/);

  const PROPERTIES = {
    layer: words(`origin scale parallaxDepth name visible solid sortorder disablepropagation
      pathfollow pathprogress pathalign`),
    effects: words(`perspective brightness copybackground color alpha pathdeform pathdeformmode
      pathdeformorientation pathdeformprogress pathdeformwidth pathdeformlength pathdeformfeather`),
    image: ['alignment'],
    text: words(`depthtest text opaquebackground backgroundcolor backgroundbrightness pointsize font padding
      horizontalalign verticalalign anchor limitrows maxrows limitwidth maxwidth limituseellipsis blockalign
      spacing msdf outline outlinethickness outlinecolor blur blursize dropshadow dropshadowsize
      dropshadowopacity dropshadowcolor dropshadowoffset`),
    sound: words('playbackmode volume mintime maxtime attenuation mindistance'),
    camera: words('fov zoom'),
    light: words(`light color intensity radius exponent innercone outercone cascadedistance0 cascadedistance1
      cascadedistance2 controlpoint`),
    particles: words(`alpha size count speed lifetime rate colorn brightness
      controlpoint0 controlpoint1 controlpoint2 controlpoint3
      controlpoint4 controlpoint5 controlpoint6 controlpoint7
      controlpointangle0 controlpointangle1 controlpointangle2 controlpointangle3
      controlpointangle4 controlpointangle5 controlpointangle6 controlpointangle7`),
    scene: words(`bloom bloomstrength bloomthreshold bloomtint bloomhdrstrength bloomhdrthreshold
      bloomhdrfeather bloomhdrscatter bloomhdriterations clearenabled clearcolor ambientcolor skylightcolor
      fogdistancecolor fogdistancestart fogdistanceend fogdistancestartdensity fogdistanceenddensity
      fogheightcolor fogheightstart fogheightend fogheightstartdensity fogheightenddensity
      fov nearz farz perspectiveoverridefov camerafade camerashake camerashakespeed camerashakeamplitude
      camerashakeroughness cameraparallax cameraparallaxamount cameraparallaxdelay
      cameraparallaxmouseinfluence`),
  };

  function defineProperties(Class, names, get, set) {
    for (const name of names) {
      Object.defineProperty(Class.prototype, name, {
        enumerable: true,
        configurable: true,
        get() { return get(this, name); },
        set(value) { set(this, name, value); },
      });
    }
  }

  // The ids behind the objects scripts hold. Scripts add properties to layers, so these stay off them.
  const ids = new WeakMap();
  const idOf = (object) => ids.get(object);

  /** Callbacks run for the script that registered them, and not at all once that script is gone. */
  function owned(callback) {
    const owner = native.owner();
    return (...args) => {
      if (!native.enter(owner)) return;
      try {
        callback(...args);
      } catch (error) {
        native.report(owner, error);
      }
    };
  }

  // ---- Animations -------------------------------------------------------------------------------------

  /** What a property timeline and a puppet's animation layer share. `control(verb, value)` reaches the clock. */
  class Playback {
    #control;
    constructor(control) { this.#control = control; }
    get fps() { return this.#control('fps'); }
    get frameCount() { return this.#control('frameCount'); }
    get duration() { return this.#control('duration'); }
    get name() { return this.#control('name'); }
    get rate() { return this.#control('rate'); }
    set rate(value) { this.#control('rate', +value); }
    play() { this.#control('play'); }
    pause() { this.#control('pause'); }
    stop() { this.#control('stop'); }
    isPlaying() { return !!this.#control('isPlaying'); }
    getFrame() { return this.#control('getFrame'); }
    setFrame(frame) { this.#control('setFrame', +frame); }
  }

  const animationObjects = new Map();
  function animationObject(handle) {
    let animation = animationObjects.get(handle);
    if (!animation) {
      animation = new Playback((verb, value) => native.animation(handle, verb, value));
      animationObjects.set(handle, animation);
    }
    return animation;
  }

  /** The animation a name means: its own name first, then the property it moves. */
  function findAnimation(entries, name) {
    const found = entries.find((entry) => entry.name === name) ?? entries.find((entry) => entry.property === name);
    return found ? animationObject(found.handle) : null;
  }

  /** The same for what only a part of a layer has, whose properties start with a prefix. */
  function findPart(layer, prefix, name) {
    const entries = native.animations(layer)
      .filter((entry) => entry.property.startsWith(prefix))
      .map((entry) => ({ ...entry, property: entry.property.slice(prefix.length) }));
    return findAnimation(entries, name ?? native.property()?.replace(prefix, ''));
  }

  class AnimationLayer extends Playback {
    #layer;
    #handle;
    constructor(layer, handle) {
      super((verb, value) => native.clip(layer, handle, verb, value));
      this.#layer = layer;
      this.#handle = handle;
    }
    static handleOf(object) { return #handle in object ? object.#handle : undefined; }
    get name() { return super.name; }
    set name(value) { native.clip(this.#layer, this.#handle, 'name', String(value)); }
    addEndedCallback(callback) {
      const key = `${this.#layer}:${this.#handle}`;
      if (!endedCallbacks.has(key)) endedCallbacks.set(key, []);
      endedCallbacks.get(key).push(owned(callback));
    }
    getAnimation() { return null; }
    static {
      // For blend animations and state machines, in the order of MOTION_FUNCTIONS in MotionFunctions.h
      words(`requestTarget getTarget getState getAvailableTargetRequests setBlendParameter getBlendParameter
        resetBlendParameter resetBlendParameters`).forEach((name, index) => {
        Object.defineProperty(this.prototype, name, {
          value(...args) { return native.motion(this.#layer, this.#handle, index, ...args); },
          writable: true, configurable: true,
        });
      });
      defineProperties(this, words('blend visible additive blendin blendout blendtime'),
        (self, name) => native.clip(self.#layer, self.#handle, name),
        (self, name, value) => native.clip(self.#layer, self.#handle, name, value));
    }
  }
  const endedCallbacks = new Map();
  const clipObjects = new Map();
  function clipObject(layer, handle) {
    const key = `${layer}:${handle}`;
    if (!clipObjects.has(key)) clipObjects.set(key, new AnimationLayer(layer, handle));
    return clipObjects.get(key);
  }

  // ---- Effects and materials --------------------------------------------------------------------------

  /**
   * A material's shader values are properties under the names the editor shows them by, which only its
   * shader knows.
   */
  function material(layer, effect, index) {
    const methods = {
      getAnimation(name) { return findPart(layer, `effect:${effect}:${index}:`, name); },
    };
    return new Proxy(methods, {
      get: (target, key) => (key in target || typeof key === 'symbol' ? target[key] : native.getMaterial(layer, effect, index, key)),
      set: (target, key, value) => {
        if (typeof key === 'symbol' || !native.setMaterial(layer, effect, index, key, value)) target[key] = value;
        return true;
      },
      has: (target, key) => key in target || (typeof key === 'string' && native.getMaterial(layer, effect, index, key) !== undefined),
    });
  }

  class Effect {
    #layer;
    #index;
    #materials = [];
    constructor(layer, index) { this.#layer = layer; this.#index = index; }
    get #info() { return native.effects(this.#layer)[this.#index]; }
    get name() { return this.#info?.name; }
    get visible() { return native.getMaterial(this.#layer, this.#index, -1, 'visible'); }
    set visible(value) { native.setMaterial(this.#layer, this.#index, -1, 'visible', !!value); }
    getMaterialCount() { return this.#info?.materials.length ?? 0; }
    getMaterial(which) {
      const files = this.#info?.materials ?? [];
      const index = typeof which === 'number' ? which : files.indexOf(which);
      if (!(index in files)) return null;
      return (this.#materials[index] ??= material(this.#layer, this.#index, index));
    }
    setMaterialProperty(name, value) {
      for (let i = 0; i < this.getMaterialCount(); i++) native.setMaterial(this.#layer, this.#index, i, name, value);
    }
    executeMaterialFunction() {}
    getAnimation(name) {
      const property = `effect:${this.#index}:-1:visible`;
      const entries = native.animations(this.#layer).filter((entry) => entry.property === property);
      return findAnimation(entries.map((entry) => ({ ...entry, property: 'visible' })), name ?? 'visible');
    }
  }

  // ---- Textures ---------------------------------------------------------------------------------------

  class TextureAnimation {
    #layer;
    constructor(layer) { this.#layer = layer; }
    get frameCount() { return native.texture(this.#layer, 'frameCount'); }
    get duration() { return native.texture(this.#layer, 'duration'); }
    get rate() { return native.texture(this.#layer, 'rate'); }
    set rate(value) { native.texture(this.#layer, 'rate', +value); }
    play() { native.texture(this.#layer, 'play'); }
    pause() { native.texture(this.#layer, 'pause'); }
    stop() { native.texture(this.#layer, 'stop'); }
    join() { native.texture(this.#layer, 'join'); }
    isPlaying() { return native.texture(this.#layer, 'isPlaying'); }
    getFrame() { return native.texture(this.#layer, 'getFrame'); }
    getFrameCount() { return this.frameCount; }
    setFrame(frame) { native.texture(this.#layer, 'setFrame', +frame); }
  }

  class VideoTexture {
    #layer;
    #ended = [];
    constructor(layer) { this.#layer = layer; }
    /** Runs the callbacks when the video has just reached its end. */
    static check(video) {
      if (video.#ended.length && native.video(video.#layer, 'ended')) for (const callback of video.#ended) callback();
    }
    get duration() { return native.video(this.#layer, 'duration'); }
    get rate() { return native.video(this.#layer, 'rate'); }
    set rate(value) { native.video(this.#layer, 'rate', +value); }
    get loop() { return native.video(this.#layer, 'loop'); }
    set loop(value) { native.video(this.#layer, 'loop', !!value); }
    play() { native.video(this.#layer, 'play'); }
    pause() { native.video(this.#layer, 'pause'); }
    stop() { native.video(this.#layer, 'stop'); }
    isPlaying() { return native.video(this.#layer, 'isPlaying'); }
    getCurrentTime() { return native.video(this.#layer, 'time'); }
    setCurrentTime(time) { native.video(this.#layer, 'time', +time); }
    addEndedCallback(callback) { this.#ended.push(owned(callback)); }
  }

  // ---- Layers -----------------------------------------------------------------------------------------

  class Layer {
    #effects = [];
    #texture;
    #video;

    get angles() { return native.get(idOf(this), 'angles')?.multiply(DEGREES); }
    set angles(value) { native.set(idOf(this), 'angles', new Vec3(value).multiply(1 / DEGREES)); }

    getAnimation(name) { return findAnimation(native.animations(idOf(this)), name ?? native.property()); }
    getTransformMatrix() { return new Mat4(native.matrix(idOf(this))); }
    getParent() { return layerOf(native.parent(idOf(this))); }
    getChildren() { return native.children(idOf(this)).map(layerOf); }
    /** The name of a point on a puppet's bones may come second. */
    setParent(parent, ...rest) {
      native.setParent(idOf(this), resolve(parent) ?? 0, rest.find((value) => typeof value === 'boolean') ?? false,
        rest.find((value) => typeof value === 'string') ?? '');
    }

    rotateObjectSpace(angles) {
      this.angles = Mat4.fromEuler(this.angles).multiply(Mat4.fromEuler(new Vec3(angles).multiply(DEGREES))).extractEuler();
    }
    lookAt(center, up) { this.#turn(center, up, false); }
    lookAtYaw(center, up) { this.#turn(center, up, true); }
    lookAtSmooth(center, speed, up) { this.#turn(center, up, false, speed ?? 360); }
    lookAtYawSmooth(center, speed, up) { this.#turn(center, up, true, speed ?? 360); }

    #turn(center, up = new Vec3(0, 1, 0), yaw = false, speed) {
      const parent = this.getParent()?.getTransformMatrix() ?? Mat4.identity();
      const local = parent.inverse();
      let forward = local.transformPoint(new Vec3(center)).subtract(this.origin);
      let axis = local.transformDirection(new Vec3(up));
      axis = axis.normalize();
      if (yaw) forward = forward.subtract(axis.multiply(forward.dot(axis)));
      const right = axis.cross(forward);
      if (forward.lengthSqr() === 0 || right.lengthSqr() === 0) return;
      forward = forward.normalize();
      const x = right.normalize();
      let target = Mat4.fromBasis(x, forward.cross(x), forward);
      if (speed !== undefined) {
        const now = Mat4.fromEuler(this.angles);
        const turn = now.transpose().multiply(target);
        const cosine = Math.max(-1, Math.min(1, (turn.m[0] + turn.m[5] + turn.m[10] - 1) / 2));
        const angle = Math.acos(cosine) * DEGREES;
        const step = speed * engine.frametime;
        if (angle > step) {
          const around = new Vec3(turn.m[6] - turn.m[9], turn.m[8] - turn.m[2], turn.m[1] - turn.m[4]);
          // Facing exactly away leaves no axis to read, and any one across the view will do
          target = now.rotate(step, around.lengthSqr() < 1e-12 ? new Vec3(0, 1, 0) : around);
        }
      }
      this.angles = target.extractEuler();
    }

    toConfigString() { return idOf(this); }

    // Shared by images and texts
    static effects = {
      size: { enumerable: true, configurable: true, get() { return native.get(idOf(this), 'size'); } },
      getEffectCount: { value() { return native.effects(idOf(this)).length; } },
      getEffect: {
        value(which) {
          const effects = native.effects(idOf(this));
          const index = typeof which === 'number' ? which : effects.findIndex((effect) => effect.name === which);
          if (!(index in effects)) return null;
          return (this.#effects[index] ??= new Effect(idOf(this), index));
        },
      },
    };
    static images = {
      getTextureAnimation: {
        value() { return (this.#texture ??= new TextureAnimation(idOf(this))); },
      },
      getVideoTexture: {
        value() { return native.video(idOf(this), 'exists') ? (this.#video ??= new VideoTexture(idOf(this))) : null; },
      },
    };
    static checkVideo(layer) { if (layer.#video) VideoTexture.check(layer.#video); }
  }

  const animated = {
    getAnimationLayerCount() { return native.clips(idOf(this)).length; },
    getAnimationLayer(which) {
      const layer = idOf(this);
      const handles = native.clips(layer);
      const handle = typeof which === 'number'
        ? handles[which]
        : handles.find((candidate) => native.clip(layer, candidate, 'name') === which);
      return handle === undefined ? null : clipObject(layer, handle);
    },
    createAnimationLayer(animation, config) { return addClip(idOf(this), animation, config, false); },
    playSingleAnimation(animation, config) { return addClip(idOf(this), animation, config, true); },
    destroyAnimationLayer(which) {
      const handle = typeof which === 'object' && which !== null
        ? AnimationLayer.handleOf(which)
        : AnimationLayer.handleOf(this.getAnimationLayer(which) ?? {});
      if (handle === undefined) return false;
      endedCallbacks.delete(`${idOf(this)}:${handle}`);
      clipObjects.delete(`${idOf(this)}:${handle}`);
      return native.removeClip(idOf(this), handle);
    },
  };

  function addClip(layer, animation, config, once) {
    const settings = { ...(typeof animation === 'object' ? animation : { animation }), ...config };
    const handle = native.addClip(layer, configString(settings), once);
    return handle ? clipObject(layer, handle) : null;
  }

  function mixin(Class, methods) {
    for (const [name, value] of Object.entries(methods))
      Object.defineProperty(Class.prototype, name, { value, writable: true, configurable: true });
  }

  class EffectLayer extends Layer {}
  Object.defineProperties(EffectLayer.prototype, Layer.effects);
  class ImageLayer extends EffectLayer {}
  Object.defineProperties(ImageLayer.prototype, Layer.images);
  mixin(ImageLayer, animated);
  class TextLayer extends EffectLayer {}
  class ModelLayer extends Layer {}
  mixin(ModelLayer, animated);
  class LightLayer extends Layer {}
  /** Its paths play by themselves; picking one from a script is not supported, so to a script it has none. */
  class CameraLayer extends Layer {
    getPathCount() { return 0; }
    getPath() { return null; }
    getCurrentPath() { return null; }
    playPath() { return false; }
    queuePath() { return false; }
    skipPath() {}
    restartSequence() { native.cameraPaths(idOf(this), 'restart'); }
    isSequenceFinished() { return native.cameraPaths(idOf(this), 'finished'); }
  }
  class SoundLayer extends Layer {
    play() { native.sound(idOf(this), 'play'); }
    pause() { native.sound(idOf(this), 'pause'); }
    stop() { native.sound(idOf(this), 'stop'); }
    isPlaying() { return native.sound(idOf(this), 'isPlaying'); }
  }
  class ParticleInstance {
    constructor(id) { ids.set(this, id); }
    getAnimation(name) { return findPart(idOf(this), 'instance:', name); }
  }
  class ParticleSystem extends Layer {
    #instance;
    play() { native.particles(idOf(this), 'play'); }
    pause() { native.particles(idOf(this), 'pause'); }
    stop() { native.particles(idOf(this), 'stop'); }
    isPlaying() { return native.particles(idOf(this), 'isPlaying'); }
    get instance() { return (this.#instance ??= new ParticleInstance(idOf(this))); }
  }

  const getProperty = (self, name) => native.get(idOf(self), name);
  const setProperty = (self, name, value) => { native.set(idOf(self), name, value); };
  defineProperties(Layer, PROPERTIES.layer, getProperty, setProperty);
  defineProperties(EffectLayer, PROPERTIES.effects, getProperty, setProperty);
  defineProperties(ModelLayer, ['alpha', 'color'], getProperty, setProperty);
  defineProperties(ImageLayer, PROPERTIES.image, getProperty, setProperty);
  defineProperties(TextLayer, PROPERTIES.text, getProperty, setProperty);
  defineProperties(SoundLayer, PROPERTIES.sound, getProperty, setProperty);
  defineProperties(CameraLayer, PROPERTIES.camera, getProperty, setProperty);
  defineProperties(LightLayer, PROPERTIES.light, getProperty, setProperty);
  // A particle layer's own `alpha` and the like are its instance's, kept apart from the layer's properties
  defineProperties(ParticleInstance, PROPERTIES.particles,
    (self, name) => native.get(idOf(self), `instance:${name}`),
    (self, name, value) => { native.set(idOf(self), `instance:${name}`, value); });

  const LAYER_CLASSES = {
    image: ImageLayer, text: TextLayer, model: ModelLayer, light: LightLayer, sound: SoundLayer, particle: ParticleSystem,
    camera: CameraLayer,
  };
  const layers = new Map();

  /** The one object of a layer, or null when the id has none. */
  function layerOf(id) {
    const known = layers.get(id);
    if (known) return known;
    const kind = native.kind(id);
    if (kind === undefined) return null;
    const layer = new (LAYER_CLASSES[kind] ?? Layer)();
    ids.set(layer, id);
    layers.set(id, layer);
    return layer;
  }

  /** The id of a layer given by its object, its place in the scene, its name or its id as text. */
  function resolve(which) {
    if (which === null || which === undefined) return undefined;
    if (typeof which === 'object') return native.kind(idOf(which)) === undefined ? undefined : idOf(which);
    const order = native.layers();
    if (typeof which === 'number') return order[which];
    return order.find((id) => native.get(id, 'name') === which) ?? order.find((id) => String(id) === which);
  }

  // ---- The scene --------------------------------------------------------------------------------------

  /** Vectors are written as "x y z", as scene.json has them, and layers as their ids. */
  const configString = (value) => JSON.stringify(value, (_key, part) => (part?.toConfigString ? part.toConfigString() : part));

  class Scene {
    getLayer(which) { return layerOf(resolve(which)); }
    getLayerByID(id) { return layerOf(Number(id)); }
    getLayerCount() { return native.layers().length; }
    enumerateLayers() { return native.layers().map(layerOf); }
    getLayerIndex(which) { return native.layers().indexOf(resolve(which)); }
    sortLayer(which, index) {
      const id = resolve(which);
      return id !== undefined && native.sort(id, Math.trunc(index));
    }
    destroyLayer(which) {
      const id = resolve(which);
      return id !== undefined && native.destroy(id);
    }
    createLayer(configuration, index) {
      const config = typeof configuration === 'string' ? assetLayer(configuration) : { ...(configuration ?? solidLayer()) };
      if (typeof config.image === 'string') config.image = assetName(config.image) ?? config.image;
      if (config.angles !== undefined) config.angles = new Vec3(config.angles).multiply(1 / DEGREES);
      const place = placeOf(index);
      return place === undefined ? null : layerOf(native.create(configString(config), place));
    }
    duplicateLayer(which) {
      const copy = (id, parent) => {
        const config = native.config(id, true);
        if (config === undefined) return undefined;
        const children = native.children(id);
        const made = native.create(JSON.stringify({ ...JSON.parse(config), parent }), native.layers().indexOf(id) + 1);
        if (made !== undefined) for (const child of children) copy(child, made);
        return made;
      };
      const id = resolve(which);
      return id === undefined ? null : layerOf(copy(id, native.parent(id)));
    }
    getInitialLayerConfig(which) {
      const id = resolve(which);
      const config = id === undefined ? undefined : native.config(id);
      return config === undefined ? null : JSON.parse(config);
    }
    getAnimation(name) {
      for (const id of [0, ...native.layers()]) {
        const found = findAnimation(native.animations(id), name);
        if (found) return found;
      }
      return null;
    }
    getCameraTransforms() {
      const [eye, center, up, zoom] = native.camera();
      return { eye, center, up, zoom };
    }
    setCameraTransforms(transforms) {
      const now = this.getCameraTransforms();
      native.camera(...['eye', 'center', 'up'].map((key) => new Vec3(transforms[key] ?? now[key])), transforms.zoom ?? now.zoom);
      return true;
    }
    getActiveCamera() { return layerOf(native.activeCamera()); }
    setActiveCamera(camera) {
      if (camera === null || camera === undefined) return native.setActiveCamera();
      const id = resolve(camera);
      return id !== undefined && native.setActiveCamera(id);
    }
  }
  defineProperties(Scene, PROPERTIES.scene, (_self, name) => native.get(0, name), (_self, name, value) => { native.set(0, name, value); });
  for (const name of ['fogdistance', 'fogheight'])
    Object.defineProperty(Scene.prototype, name, { enumerable: true, get: () => native.get(0, name) });

  function placeOf(index) {
    if (index === undefined || index === null) return -1;
    if (typeof index === 'number') return Math.trunc(index);
    const own = native.layers().indexOf(idOf(globalThis.thisLayer));
    return own < 0 ? undefined : index === 'before' ? own : own + 1;
  }

  /**
   * A file by the name its script knows. Publishing moves the files of an asset from the Workshop into a
   * folder of the asset's own, which is told by where the files of the script's layer are.
   */
  const assetNames = new Map();
  function assetName(file) {
    const own = globalThis.thisLayer && native.config(idOf(globalThis.thisLayer))?.match(/\/workshop\/\d+\//)?.[0];
    const key = `${own}:${file}`;
    if (!assetNames.has(key)) {
      const moved = own && file.replace('/', own);
      assetNames.set(key, native.assetExists(file) ? file : moved && native.assetExists(moved) ? moved : null);
    }
    return assetNames.get(key);
  }

  const solidLayer = () => ({ image: 'models/util/solidlayer.json' });
  function assetLayer(named) {
    const file = assetName(named) ?? named;
    if (file.startsWith('particles/')) return { particle: file };
    if (/\.(mdl|obj|fbx|gltf|glb)$/i.test(file)) return { model: file };
    if (/\.(mp3|ogg|wav|flac)$/i.test(file)) return { sound: [file] };
    return { image: file };
  }

  const scene = new Scene();
  Object.defineProperty(globalThis, 'thisScene', { value: scene, enumerable: true });

  // ---- The engine -------------------------------------------------------------------------------------

  const answers = {
    isDesktopDevice: true, isMobileDevice: false, isWallpaper: true, isScreensaver: false, isRunningInEditor: false,
  };
  for (const [name, answer] of Object.entries(answers)) engine[name] = () => answer;
  engine.isPortrait = () => engine.screenResolution.x < engine.screenResolution.y;
  engine.isLandscape = () => !engine.isPortrait();
  engine.isObjectValid = (object) => {
    const id = object && idOf(object);
    return id === undefined ? object !== null && object !== undefined : native.kind(id) !== undefined;
  };
  engine.registerAsset = (file) => (typeof file === 'string' ? assetName(file) : null);
  Object.defineProperty(engine, 'userProperties', { enumerable: true, get: () => native.userProperties() });

  const EASINGS = {
    linear: (t) => t,
    easeIn: (t) => t * t,
    easeOut: (t) => 1 - (1 - t) * (1 - t),
    easeInOut: (t) => (t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t)),
  };

  /** The first member given, in seconds; the names say which are milliseconds. */
  function seconds(options, names, fallback) {
    const name = names.find((candidate) => options?.[candidate] !== undefined);
    if (name === undefined && fallback !== undefined) return fallback;
    const value = options?.[name];
    if (!Number.isFinite(value) || value < 0) throw new TypeError(`engine.animate needs a finite ${names.join(', ')} of 0 or more`);
    return name.endsWith('seconds') && !name.endsWith('milliseconds') ? value : value / 1000;
  }

  const mixed = (from, to, amount) => (typeof from === 'number' ? from + (to - from) * amount : from.mix(to, amount));
  const copied = (value) => (typeof value === 'number' ? value : value.copy());

  let running = [];
  let finished = [];

  engine.animate = function animate(target, property, ...rest) {
    const from = rest.length > 2 ? copied(rest.shift()) : undefined;
    const [to, options] = rest;
    const functions = typeof target === 'function';
    const easing = EASINGS[options?.easing ?? 'linear'];
    if (!easing) throw new TypeError(`engine.animate has no easing ${options.easing}`);

    const animation = {
      target, property, from, to: copied(to), easing,
      duration: seconds(options, ['milliseconds', 'seconds', 'duration']),
      wait: seconds(options, ['delaymilliseconds', 'delayseconds', 'delay'], 0),
      elapsed: 0,
      owner: native.owner(),
      state: 'active',
      then: [],
      onComplete: options.onComplete,
      onCancelled: options.onCancelled,
      read: functions ? target : () => target[property],
      write: functions ? property : (value) => { target[property] = value; },
    };
    for (const other of running) if (other.target === target && other.property === property) cancel(other);
    running.push(animation);
    if (from !== undefined && animation.wait === 0) animation.write(copied(from));

    const handle = () => cancel(animation);
    // Object.assign would keep the function's own `length` and `name`
    handle.then = (callback) => {
      if (animation.state === 'active' || animation.state === 'completing') animation.then.push(callback);
      else if (animation.state === 'completed') callback();
      return handle;
    };
    return handle;
  };

  function cancel(animation) {
    if (animation.state !== 'active') return false;
    animation.state = 'cancelled';
    finished.push(animation);
    return true;
  }

  function advance(animation, delta) {
    if (animation.wait > 0) {
      animation.wait -= delta;
      if (animation.wait > 0) return;
      delta = -animation.wait;
      animation.wait = 0;
    }
    animation.from ??= copied(animation.read());
    animation.elapsed += delta;
    const amount = animation.duration > 0 ? Math.min(1, animation.elapsed / animation.duration) : 1;
    animation.write(amount === 1 ? copied(animation.to) : mixed(animation.from, animation.to, animation.easing(amount)));
    if (amount < 1) return;
    animation.state = 'completing';
    finished.push(animation);
  }

  function tickAnimations(delta) {
    for (const animation of running) {
      if (animation.state !== 'active' || !native.enter(animation.owner)) continue;
      try {
        advance(animation, delta);
      } catch (error) {
        native.report(animation.owner, error);
        cancel(animation);
      }
    }
    const done = finished;
    finished = [];
    for (const animation of done) {
      const call = (callback) => {
        if (typeof callback !== 'function' || !native.enter(animation.owner)) return;
        try {
          callback();
        } catch (error) {
          native.report(animation.owner, error);
        }
      };
      if (animation.state === 'cancelled') {
        call(animation.onCancelled);
        continue;
      }
      call(animation.onComplete);
      for (const callback of animation.then) call(callback);
      animation.state = 'completed';
    }
    running = running.filter((animation) => animation.state === 'active' && native.owns(animation.owner));
  }

  // ---- What the renderer calls ------------------------------------------------------------------------

  return {
    tick(delta) {
      tickAnimations(delta);
      for (const layer of layers.values()) Layer.checkVideo(layer);
    },
    layer: layerOf,
    /** What `thisObject` is in a script on this property of the layer. */
    bound(id, property) {
      if (id === 0) return scene;
      const [kind, effect, index] = property.split(':');
      if (kind === 'instance') return layerOf(id).instance;
      if (kind !== 'effect') return layerOf(id);
      const owner = layerOf(id).getEffect(Number(effect));
      return Number(index) < 0 ? owner : owner.getMaterial(Number(index));
    },
    clipEnded(layer, handle) { for (const callback of endedCallbacks.get(`${layer}:${handle}`) ?? []) callback(); },
    layerRemoved(id) {
      layers.delete(id);
      for (const map of [endedCallbacks, clipObjects])
        for (const key of map.keys()) if (key.startsWith(`${id}:`)) map.delete(key);
      for (const handle of animationObjects.keys())
        if (native.animation(handle, 'rate') === undefined) animationObjects.delete(handle);
    },
  };
});
