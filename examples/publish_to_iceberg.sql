SELECT * FROM root_build_index('/data/events/*.root','PaEvent','/PaEvent/vecParticle/flags',
    '/data/root-index', dictionary := '/data/libPhast.so');
SELECT count(*) FROM read_root_dataset('/data/root-index','/PaEvent/vecParticle/flags',
    dictionary := '/data/libPhast.so');
