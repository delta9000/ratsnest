importScripts('compiler.js');

onmessage = async ({data: {files, seconds}}) => {
  let engine;
  try {
    engine = await createCompiler();
  } catch {
    return postMessage({error:'Could not load the compiler. Check your connection and compile again.'});
  }
  try {
    engine.FS.mkdir('lib');
    for (const [path, text] of Object.entries(files)) engine.FS.writeFile(path, text);
    const error = engine.ccall('render', 'string', ['number'], [seconds]);
    if (error) {
      const issues = [];
      const field = (i, k) => engine.ccall('diagnostic', 'string', ['number','number'], [i,k]);
      for (let i = 0; i < 50; i++) {
        const message = field(i, 0);
        if (!message) break;
        issues.push({message, file:field(i,1), line:Number(field(i,2)), col:Number(field(i,3))});
      }
      return postMessage({issues:issues.length ? issues : [{message:error, file:'score.patch'}]});
    }
    if (seconds === 0) return postMessage({issues:[]});
    const wav = engine.FS.readFile('music.wav');
    postMessage({wav}, [wav.buffer]);
  } catch (e) {
    postMessage({error: String(e)});
  }
};
