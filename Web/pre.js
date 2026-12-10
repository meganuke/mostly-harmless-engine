// --pre-js runs before addRunDependency exists. preRun runs after it is installed,
// and run() waits there while the project files are fetched.
Module['mhFiles'] = {};
// The packs fetched so far, by name: a scene's pack is fetched once.
Module['mhPacks'] = {};
if (location.protocol === 'file:') {
  var mhEarlyStatus = document.getElementById('mh-status');
  if (mhEarlyStatus) {
    mhEarlyStatus.textContent = 'Serve this folder. Opening the html from disk does not load the project files.';
  }
}

// A pack (Files.cpp): "MHPK", u32 version, u32 count, u64 index offset; then the files; then
// the index: per file a u16 path length, the path, a u64 offset, a u64 stored size and a u64
// size. An entry stored smaller than its size is a zlib stream, which the browser inflates.
// The entries are handed over as if each had been fetched on its own; those stored as they
// are stay views of the one buffer. Resolves when every entry is in `files`.
function mhUnpack(name, bytes, files) {
  var view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (bytes.length < 20 || view.getUint32(0, true) !== 0x4b50484d) {
    throw new Error(name + ' is not a pack');
  }
  if (view.getUint32(4, true) !== 2) {
    throw new Error(name + ' is a pack this player does not read');
  }
  var count = view.getUint32(8, true);
  // The high halves are zero: a page does not load 4 GB.
  var at = view.getUint32(12, true);
  var folder = name.indexOf('/') >= 0 ? name.slice(0, name.lastIndexOf('/') + 1) : '';
  var decoder = new TextDecoder('utf-8');
  var waits = [];
  function inflate(path, stored, size) {
    var stream = new Blob([stored]).stream().pipeThrough(new DecompressionStream('deflate'));
    return new Response(stream).arrayBuffer().then(function(buffer) {
      if (buffer.byteLength !== size) {
        throw new Error(path + ' in ' + name + ' is damaged');
      }
      files[folder + path] = new Uint8Array(buffer);
    });
  }
  for (var i = 0; i < count; ++i) {
    var length = view.getUint16(at, true);
    var path = decoder.decode(bytes.subarray(at + 2, at + 2 + length));
    at += 2 + length;
    var offset = view.getUint32(at, true);
    var stored = view.getUint32(at + 8, true);
    var size = view.getUint32(at + 16, true);
    at += 24;
    if (stored === size) {
      files[folder + path] = bytes.subarray(offset, offset + stored);
    } else {
      waits.push(inflate(path, bytes.subarray(offset, offset + stored), size));
    }
  }
  return Promise.all(waits);
}

// The whole of a response, telling how far it is as it comes. `known` is its size when the
// server says it.
function mhFetchBytes(name, onProgress) {
  return fetch(name).then(function(response) {
    if (!response.ok) {
      throw new Error(name);
    }
    var known = Number(response.headers.get('Content-Length')) || 0;
    if (!response.body || !response.body.getReader) {
      return response.arrayBuffer().then(function(buffer) {
        onProgress(buffer.byteLength, buffer.byteLength);
        return new Uint8Array(buffer);
      });
    }
    var reader = response.body.getReader();
    var chunks = [];
    var received = 0;
    function pump() {
      return reader.read().then(function(step) {
        if (step.done) {
          var whole = new Uint8Array(received);
          var at = 0;
          for (var i = 0; i < chunks.length; ++i) {
            whole.set(chunks[i], at);
            at += chunks[i].length;
          }
          onProgress(received, received);
          return whole;
        }
        chunks.push(step.value);
        received += step.value.length;
        onProgress(received, known);
        return pump();
      });
    }
    return pump();
  });
}

// An optimized page carries its program deflated, as index.wasm.z: fetched, inflated by the
// browser and compiled from the bytes. A page that has index.wasm as it is (a development
// build) takes the usual path, compiling while it downloads.
Module['instantiateWasm'] = function(imports, receive) {
  function fail(err) {
    console.error(err);
    var statusNode = document.getElementById('mh-status');
    if (statusNode) {
      statusNode.textContent = 'Could not load the game';
    }
  }
  fetch('index.wasm.z').then(function(response) {
    if (!response.ok || !response.body || typeof DecompressionStream === 'undefined') {
      return WebAssembly.instantiateStreaming(fetch('index.wasm'), imports);
    }
    var inflated = response.body.pipeThrough(new DecompressionStream('deflate'));
    return new Response(inflated).arrayBuffer().then(function(bytes) {
      return WebAssembly.instantiate(bytes, imports);
    });
  }).then(function(result) {
    receive(result.instance, result.module);
  }).catch(fail);
  return {};
};

function mhLoadProjectFiles() {
  var statusNode = document.getElementById('mh-status');
  if (location.protocol === 'file:') {
    if (statusNode) {
      statusNode.textContent = 'Serve this folder. Opening the html from disk does not load the project files.';
    }
    Module['addRunDependency']('mh-files');
    return;
  }
  Module['addRunDependency']('mh-files');
  fetch('files.json')
    .then(function(response) {
      if (!response.ok) {
        throw new Error('files.json');
      }
      return response.json();
    })
    .then(function(list) {
      // Megabytes when a file says its size (the pack does); else files done of the total.
      var got = {};
      var sizes = {};
      var done = 0;
      function show() {
        if (!statusNode) {
          return;
        }
        var bytes = 0;
        var total = 0;
        var sized = true;
        for (var i = 0; i < list.length; ++i) {
          bytes += got[list[i]] || 0;
          total += sizes[list[i]] || 0;
          sized = sized && sizes[list[i]] > 0;
        }
        if (sized && total > 0) {
          // A server that compresses says the smaller size: never past 99 before it is done.
          statusNode.textContent = 'Loading ' + Math.min(99, Math.floor(100 * bytes / total)) + '%';
        } else {
          statusNode.textContent = 'Loading ' + done + ' / ' + list.length;
        }
      }
      return Promise.all(list.map(function(name) {
        return mhFetchBytes(name, function(received, known) {
          got[name] = received;
          sizes[name] = known;
          show();
        }).then(function(bytes) {
          ++done;
          show();
          if (/.mhpack$/i.test(name)) {
            if (statusNode) {
              statusNode.textContent = 'Unpacking';
            }
            Module['mhPacks'][name.toLowerCase()] = true;
            return mhUnpack(name, bytes, Module['mhFiles']);
          }
          Module['mhFiles'][name] = bytes;
        });
      }));
    })
    .then(function() {
      Module['removeRunDependency']('mh-files');
    })
    .catch(function(err) {
      if (statusNode) {
        statusNode.textContent = 'Could not load ' + (err && err.message ? err.message : 'the project files');
      }
      console.error(err);
    });
}

var mhPreRun = Module['preRun'];
if (!mhPreRun) {
  Module['preRun'] = [mhLoadProjectFiles];
} else if (typeof mhPreRun === 'function') {
  Module['preRun'] = [mhPreRun, mhLoadProjectFiles];
} else {
  mhPreRun.push(mhLoadProjectFiles);
}
