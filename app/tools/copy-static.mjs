import {cpSync} from 'node:fs';
cpSync(new URL('../static/',import.meta.url),new URL('../miniprogram/',import.meta.url),{recursive:true});
