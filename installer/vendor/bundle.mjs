import {build} from 'esbuild';
await build({entryPoints:['entry.js'],bundle:true,minify:true,format:'iife',globalName:'esptool',outfile:'esptool-esp8266.js',legalComments:'inline',charset:'ascii',
 plugins:[{name:'esp8266only',setup(b){b.onLoad({filter:/esp-flasher-stub.*\.json$/},a=>/esp8266\.json$/.test(a.path)?undefined:{contents:'{}',loader:'json'})}}]});
