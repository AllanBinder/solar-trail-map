// Word list for the device password (ts::pickDeviceWord in update_logic.cpp).
// Every word is exactly 8 lowercase letters (WPA2 needs at least 8
// characters), common, easy to spell and fine to say on camera; no proper
// nouns. Sorted, written as one string of 8-letter words, 1517 words, about
// 11 KB of flash.
//
// Do NOT edit, add, remove or reorder words: a slate's password is the word
// at an index derived from its chip, so any change to this list changes the
// password of every slate on its next firmware update. The host tests check
// the length of every word, that the list is sorted and has no duplicates.

#include "update_logic.h"

namespace ts {

const char kDeviceWords[] =
    "absoluteabstractabundantacademicacceptedaccessedaccoladeaccounts"  // absolute abstract abundant academic accepted accessed accolade accounts
    "accurateachievedachieveracousticacrobatsactivelyactivityactually"  // accurate achieved achiever acoustic acrobats actively activity actually
    "adaptiveadditionadequateadhesiveadjustedadorableadvancedadvisory"  // adaptive addition adequate adhesive adjusted adorable advanced advisory
    "aerobicsaffinityairborneaircraftairfieldairlinesairplaneairspace"  // aerobics affinity airborne aircraft airfield airlines airplane airspace
    "airtightallianceallspicealphabetalthoughaltitudealuminumambition"  // airtight alliance allspice alphabet although altitude aluminum ambition
    "amethystamicableancestoranchoredanimatedannotateannuallyanswered"  // amethyst amicable ancestor anchored animated annotate annually answered
    "anteaterantelopeantiquesanythinganywhereapparentappendixappetite"  // anteater antelope antiques anything anywhere apparent appendix appetite
    "applauseapplyingapproachapprovalapricotsaptitudeaquariumaquatics"  // applause applying approach approval apricots aptitude aquarium aquatics
    "archivesarmchairaromaticarrangedarticlesartifactartisansartistic"  // archives armchair aromatic arranged articles artifact artisans artistic
    "artworksascendedaspiringassemblyassignedassortedastonishathletes"  // artworks ascended aspiring assembly assigned assorted astonish athletes
    "athleticattachedattemptsattendedattitudeaudienceauditionaviation"  // athletic attached attempts attended attitude audience audition aviation
    "awakenedbackbonebackdropbackhandbackpackbackseatbackwardbackyard"  // awakened backbone backdrop backhand backpack backseat backward backyard
    "bagpipesbakeriesbalancedballparkballroombandanasbanisterbanknote"  // bagpipes bakeries balanced ballpark ballroom bandanas banister banknote
    "banquetsbarbecuebargainsbaritonebarnyardbaseballbaselinebasement"  // banquets barbecue bargains baritone barnyard baseball baseline basement
    "bearingsbeautifybecomingbeetrootbefriendbeginnerbehaviorbelieved"  // bearings beautify becoming beetroot befriend beginner behavior believed
    "believerbenefitsbeveragebicyclesbirthdaybiscuitsblanketsblending"  // believer benefits beverage bicycles birthday biscuits blankets blending
    "blessingblinkingblissfulblizzardblockingbloomingblossomsbluebird"  // blessing blinking blissful blizzard blocking blooming blossoms bluebird
    "boardingbookcasebookendsbookmarkbookshopbookwormboostersborrowed"  // boarding bookcase bookends bookmark bookshop bookworm boosters borrowed
    "botanistbouncingboundarybouquetsbraceletbracketsbraidingbrambles"  // botanist bouncing boundary bouquets bracelet brackets braiding brambles
    "branchesbrightenbrightlybrimmingbristlesbrochurebrothersbrownies"  // branches brighten brightly brimming bristles brochure brothers brownies
    "browsingbuildersbuildingbulldogsbulletinbusinessbutteredbuzzword"  // browsing builders building bulldogs bulletin business buttered buzzword
    "cabbagescabinetscalculuscalendarcalmnesscampaigncampfirecampsite"  // cabbages cabinets calculus calendar calmness campaign campfire campsite
    "campusescanariescanoeingcanopiescanvasescapacitycapsulescaptains"  // campuses canaries canoeing canopies canvases capacity capsules captains
    "capturedcaramelscardigancardinalcarefreecarnivalcarouselcarriage"  // captured caramels cardigan cardinal carefree carnival carousel carriage
    "carrierscartoonscashmerecassettecasuallycatalystcategorycauldron"  // carriers cartoons cashmere cassette casually catalyst category cauldron
    "cautiousceilingscellularcenteredceremonychamberschampionchanging"  // cautious ceilings cellular centered ceremony chambers champion changing
    "channelschapterscharcoalchargingchariotscharismacharmingcheckers"  // channels chapters charcoal charging chariots charisma charming checkers
    "cheerfulcheeringcheetahschemicalchemistscherrieschestnutchildren"  // cheerful cheering cheetahs chemical chemists cherries chestnut children
    "chimneyschipmunkchoosingchoruseschuckledcinnamoncircuitscircular"  // chimneys chipmunk choosing choruses chuckled cinnamon circuits circular
    "citationcitizenscitywidecivilianclappingclarinetclassicsclassify"  // citation citizens citywide civilian clapping clarinet classics classify
    "cleaningclearingclickingclimatesclimbingclippersclothingclusters"  // cleaning clearing clicking climates climbing clippers clothing clusters
    "coachingcoasterscoconutscoherentcolandercollectscolorfulcombined"  // coaching coasters coconuts coherent colander collects colorful combined
    "comebackcomediancomediescomfortscommercecommunalcommutercompared"  // comeback comedian comedies comforts commerce communal commuter compared
    "compilercompletecomposedcomposercompoundcomputerconcertsconclude"  // compiler complete composed composer compound computer concerts conclude
    "concreteconfetticonifersconnectsconserveconsiderconsolesconstant"  // concrete confetti conifers connects conserve consider consoles constant
    "consumercontactscontainscontestscontinuecontourscontractcontrast"  // consumer contacts contains contests continue contours contract contrast
    "cookbookcookwarecoolnesscopilotscordlesscorduroycornmealcorridor"  // cookbook cookware coolness copilots cordless corduroy cornmeal corridor
    "costumescottagescountingcoupletscourtesycoveringcoworkercoziness"  // costumes cottages counting couplets courtesy covering coworker coziness
    "crackerscrawlingcreamerycreatingcreativecreaturecrescentcrickets"  // crackers crawling creamery creating creative creature crescent crickets
    "criteriacriticalcrossingcroutonscrowningcruisingcrumpetscrystals"  // criteria critical crossing croutons crowning cruising crumpets crystals
    "cucumberculturalcupboardcupcakescuratorscurrencycurrentscushions"  // cucumber cultural cupboard cupcakes curators currency currents cushions
    "customercyclistscylinderdaffodildaughterdaylightdazzlingdecimals"  // customer cyclists cylinder daffodil daughter daylight dazzling decimals
    "decisiondeckhanddeclareddecoratededicatedefinitedelegatedelicate"  // decision deckhand declared decorate dedicate definite delegate delicate
    "delightsdeliversdeliverydemeanordeployeddepositsdescribedeserved"  // delights delivers delivery demeanor deployed deposits describe deserved
    "designeddesignerdessertsdestineddetaileddetectordevotiondewdrops"  // designed designer desserts destined detailed detector devotion dewdrops
    "diagonaldiagramsdialoguediameterdiamondsdiligentdinosaurdiplomat"  // diagonal diagrams dialogue diameter diamonds diligent dinosaur diplomat
    "directeddirectlydirectordiscountdiscoverdiscreetdispatchdisplays"  // directed directly director discount discover discreet dispatch displays
    "distancedistinctdistrictdividenddividersdocksidedocumentdoghouse"  // distance distinct district dividend dividers dockside document doghouse
    "dogwoodsdolphinsdomesticdoorbelldoorknobdoorstepdoorwaysdoughnut"  // dogwoods dolphins domestic doorbell doorknob doorstep doorways doughnut
    "dovetaildownhilldowntowndraftingdramaticdrawingsdreamingdressing"  // dovetail downhill downtown drafting dramatic drawings dreaming dressing
    "drivewaydropletsdrumbeatdrumrollducklingdumplingdurationdwelling"  // driveway droplets drumbeat drumroll duckling dumpling duration dwelling
    "dynamicsearliestearningsearringseastwardeclecticeclipseseconomic"  // dynamics earliest earnings earrings eastward eclectic eclipses economic
    "editionseducatededucatoreggplanteighteenelectricelectronelegance"  // editions educated educator eggplant eighteen electric electron elegance
    "elementselephantelevatedelevatoreligibleeloquentembeddedembraced"  // elements elephant elevated elevator eligible eloquent embedded embraced
    "emeraldsemphasisemployeeenablingencircleendeavorenergiesengaging"  // emeralds emphasis employee enabling encircle endeavor energies engaging
    "engineerengravedenjoyingenlargedenormousenrichedensembleentirely"  // engineer engraved enjoying enlarged enormous enriched ensemble entirely
    "entranceenvelopeenvisionepilogueepisodesequalityequationequipped"  // entrance envelope envision epilogue episodes equality equation equipped
    "espressoessayistesteemedestimateeternityeveningseverydayeveryone"  // espresso essayist esteemed estimate eternity evenings everyday everyone
    "evidenceevolvingexaminedexamplesexcelledexchangeexcitingexercise"  // evidence evolving examined examples excelled exchange exciting exercise
    "exhibitsexpandedexpectedexplainsexploredexplorerexponentexported"  // exhibits expanded expected explains explored explorer exponent exported
    "exposureextendedexteriorexternaleyebrowseyeglassfabulousfacility"  // exposure extended exterior external eyebrows eyeglass fabulous facility
    "fairnessfairwaysfaithfulfalconerfamiliarfamiliesfancifulfarewell"  // fairness fairways faithful falconer familiar families fanciful farewell
    "farmlandfarmyardfashionsfastballfastenedfavoritefearlessfeasible"  // farmland farmyard fashions fastball fastened favorite fearless feasible
    "feathersfeatheryfeaturesfeedbackfeelingsfestivalfigurinefiguring"  // feathers feathery features feedback feelings festival figurine figuring
    "filamentfilteredfinalistfinancesfindingsfinishesfiresidefirewood"  // filament filtered finalist finances findings finishes fireside firewood
    "fishbowlflagpoleflagshipflamingoflapjackflashingflawlessflexible"  // fishbowl flagpole flagship flamingo flapjack flashing flawless flexible
    "flooringfloristsflotillaflounderflourishfluentlyfolklorefolktale"  // flooring florists flotilla flounder flourish fluently folklore folktale
    "followedfollowerfondnessfootballfoothillfootnotefootpathfootstep"  // followed follower fondness football foothill footnote footpath footstep
    "footwearforecastforeheadforemostforestedforesterformallyformerly"  // footwear forecast forehead foremost forested forester formally formerly
    "fortressfortunesforwardsfountainfourteenfoxglovefractionfragment"  // fortress fortunes forwards fountain fourteen foxglove fraction fragment
    "fragrantfreckledfrecklesfreehandfreewaysfreezingfrequentfreshman"  // fragrant freckled freckles freehand freeways freezing frequent freshman
    "friendlyfrontierfrostingfruitfulfullbackfunctionfunniestgalaxies"  // friendly frontier frosting fruitful fullback function funniest galaxies
    "gardenergarlandsgarmentsgatheredgazellesgemstonegenerousgenetics"  // gardener garlands garments gathered gazelles gemstone generous genetics
    "geometrygeraniumgesturesgiganticgiraffesglancinggleamingglobally"  // geometry geranium gestures gigantic giraffes glancing gleaming globally
    "gloriousgoalpostgoldfishgoodbyesgoodnessgoodwillgorgeousgraceful"  // glorious goalpost goldfish goodbyes goodness goodwill gorgeous graceful
    "graciousgradientgraduategrandsongraphicsgraphitegratefulgreatest"  // gracious gradient graduate grandson graphics graphite grateful greatest
    "greenerygreetinggrinninggroundedgrownupsguardianguidancegumdrops"  // greenery greeting grinning grounded grownups guardian guidance gumdrops
    "gymnastshabitatshaircutshallmarkhallwayshammockshandballhandbook"  // gymnasts habitats haircuts hallmark hallways hammocks handball handbook
    "handmadehandrailhandsomehandymanhappenedhappiesthardwoodharmonic"  // handmade handrail handsome handyman happened happiest hardwood harmonic
    "harvestshaystackhazelnutheadbandheadingsheadlampheadlineheadrest"  // harvests haystack hazelnut headband headings headlamp headline headrest
    "headroomheadwindhearingsheartilyheavenlyhedgehogheightenheirloom"  // headroom headwind hearings heartily heavenly hedgehog heighten heirloom
    "heritagehexagonshibiscushighlandhighwayshillsidehilltopshistoric"  // heritage hexagons hibiscus highland highways hillside hilltops historic
    "hobbyistholidayshomelandhomemadehomesickhometownhomeworkhonestly"  // hobbyist holidays homeland homemade homesick hometown homework honestly
    "honeybeehoneydewhonoraryhorizonshotcakeshoveringhumanityhumidity"  // honeybee honeydew honorary horizons hotcakes hovering humanity humidity
    "humoroushundredshydrogenidentifyidentityillusionimaginedimported"  // humorous hundreds hydrogen identify identity illusion imagined imported
    "improvedinclinedincludedincomingincreaseindexingindicateindirect"  // improved inclined included incoming increase indexing indicate indirect
    "industryinfinityinformalinherentinitialsinkwellsinquiredinsights"  // industry infinity informal inherent initials inkwells inquired insights
    "inspiredinstanceinstinctinsulateintegersintegralintendedinteract"  // inspired instance instinct insulate integers integral intended interact
    "interestinteriorinternalinternetintervalintrepidinventedinventor"  // interest interior internal internet interval intrepid invented inventor
    "investorinvitinginvoicesinvolvedirrigateislanderjamboreejetliner"  // investor inviting invoices involved irrigate islander jamboree jetliner
    "journalsjourneysjoyfullyjoystickjubilantjudgmentjugglersjunction"  // journals journeys joyfully joystick jubilant judgment jugglers junction
    "kangarookayakingkeepsakekeyboardkeychainkeyholeskickballkilogram"  // kangaroo kayaking keepsake keyboard keychain keyholes kickball kilogram
    "kilowattkindlingkindnesskingdomskitchensknapsackknittinglacrosse"  // kilowatt kindling kindness kingdoms kitchens knapsack knitting lacrosse
    "ladybugslakesidelandfalllandingslandlinelandmarklanguagelanterns"  // ladybugs lakeside landfall landings landline landmark language lanterns
    "larkspurlatitudelaughinglaughterlaunchedlaureatelavenderlayering"  // larkspur latitude laughing laughter launched laureate lavender layering
    "leapfroglearnerslearninglecturesleftoverlemonadeleopardslicensed"  // leapfrog learners learning lectures leftover lemonade leopards licensed
    "lifeboatlifelinelifelonglifetimelightinglikewiselimericklinguist"  // lifeboat lifeline lifelong lifetime lighting likewise limerick linguist
    "listenedlistenerliteracyliteraryliteratelobsterslocalitylocation"  // listened listener literacy literary literate lobsters locality location
    "lodgingslogbookslollipoplovinglylowlandsluckiestlukewarmluminous"  // lodgings logbooks lollipop lovingly lowlands luckiest lukewarm luminous
    "lunchboxluncheonlustrousmacaronimachinesmagazinemagicianmagnetic"  // lunchbox luncheon lustrous macaroni machines magazine magician magnetic
    "magnoliamahoganymainlandmaintainmajesticmajoritymallardsmammoths"  // magnolia mahogany mainland maintain majestic majority mallards mammoths
    "managersmandarinmandolinmanuallymapmakermarathonmarigoldmarinade"  // managers mandarin mandolin manually mapmaker marathon marigold marinade
    "maritimemarketedmarkingsmarveledmasteredmatchboxmaterialmeantime"  // maritime marketed markings marveled mastered matchbox material meantime
    "measuredmeasuresmechanicmedalistmediatormedievalmeetingsmelodies"  // measured measures mechanic medalist mediator medieval meetings melodies
    "membranememorialmemoriesmerchantmermaidsmessagesmetallicmetaphor"  // membrane memorial memories merchant mermaids messages metallic metaphor
    "midfieldmidnightmidpointmigratedmilepostmineralsminimizeminstrel"  // midfield midnight midpoint migrated milepost minerals minimize minstrel
    "miraclesmirroredmischiefmobilitymodelingmoderatemodifiedmoisture"  // miracles mirrored mischief mobility modeling moderate modified moisture
    "moleculemomentummonarchsmonogrammonorailmonumentmoonbeammoonwalk"  // molecule momentum monarchs monogram monorail monument moonbeam moonwalk
    "mooringsmorningsmotivatemotoristmountainmovementmudflatsmulberry"  // moorings mornings motivate motorist mountain movement mudflats mulberry
    "multiplemuralistmushroommusicalsmusiciannarratornationalnautical"  // multiple muralist mushroom musicals musician narrator national nautical
    "navigatenecklaceneighbornestlingnewcomernewsroomnicknamenineteen"  // navigate necklace neighbor nestling newcomer newsroom nickname nineteen
    "nominatenoontimenormallynorthernnotationnotebooknovelistnumbered"  // nominate noontime normally northern notation notebook novelist numbered
    "numeralsnumerousnurturednutrientobservedobserverobstacleobtained"  // numerals numerous nurtured nutrient observed observer obstacle obtained
    "occasionoccupantoccupiedodometerofferingofficialoffshoreoffstage"  // occasion occupant occupied odometer offering official offshore offstage
    "oncomingonlookeropeningsoperatoropinionsoppositeopticianoptimism"  // oncoming onlooker openings operator opinions opposite optician optimism
    "optionalorbitingorchardsordinaryorganistorganizeorientedoriginal"  // optional orbiting orchards ordinary organist organize oriented original
    "ornamentoutboardoutdoorsoutfieldoutgoingoutlinedoutlinesoutreach"  // ornament outboard outdoors outfield outgoing outlined outlines outreach
    "outshineovationsovercastovercoatoverflowoverheadoverlandoverlook"  // outshine ovations overcast overcoat overflow overhead overland overlook
    "overseasovertimeoverviewpackagedpaddlingpaintboxpainterspainting"  // overseas overtime overview packaged paddling paintbox painters painting
    "pancakespanoramaparadiseparakeetparallelparasolsparklandparsnips"  // pancakes panorama paradise parakeet parallel parasols parkland parsnips
    "particlepartnerspassagespasserbypassportpastoralpastriespastures"  // particle partners passages passerby passport pastoral pastries pastures
    "pathwayspatiencepatternspavementpavilionpawprintpeacefulpeacocks"  // pathways patience patterns pavement pavilion pawprint peaceful peacocks
    "peculiarpedestalpeekaboopelicanspendulumpenguinspennantsperceive"  // peculiar pedestal peekaboo pelicans pendulum penguins pennants perceive
    "periodicpersonalpetuniaspheasantphysicalpicturespigmentspinecone"  // periodic personal petunias pheasant physical pictures pigments pinecone
    "pinpointpinwheelpioneerspipelinepizzeriaplacematplannersplanning"  // pinpoint pinwheel pioneers pipeline pizzeria placemat planners planning
    "plantersplateausplatformplatinumplaybackplaybookplaymateplayroom"  // planters plateaus platform platinum playback playbook playmate playroom
    "playtimepleasantpleasingpolishedpolitelypolygonsponytailpopulate"  // playtime pleasant pleasing polished politely polygons ponytail populate
    "porridgeportableportionsportraitpositionpositivepossiblepostcard"  // porridge portable portions portrait position positive possible postcard
    "postmarkpotatoespowderedpowerfulpracticeprairiesprancingprecious"  // postmark potatoes powdered powerful practice prairies prancing precious
    "preparedpresencepresentspreservepressureprestigepretzelsprevious"  // prepared presence presents preserve pressure prestige pretzels previous
    "primroseprincessprintersprintingpriorityprobableproducedproducer"  // primrose princess printers printing priority probable produced producer
    "productsprofilesprofoundprogramsprogressprojectsprolificpromised"  // products profiles profound programs progress projects prolific promised
    "properlypropertyproposalprospectproteinsproverbsprovidedprovince"  // properly property proposal prospect proteins proverbs provided province
    "prudencepubliclypuddingspulloverpumpkinspunctualpurchasepurposes"  // prudence publicly puddings pullover pumpkins punctual purchase purposes
    "pyramidsquadrantquantityquartersquartetsquestionquiltingquotient"  // pyramids quadrant quantity quarters quartets question quilting quotient
    "raccoonsradianceradiatorradishesrailroadrailwaysrainbowsraincoat"  // raccoons radiance radiator radishes railroad railways rainbows raincoat
    "raindroprainfallrandomlyrationalreactionreadablereadingsrebounds"  // raindrop rainfall randomly rational reaction readable readings rebounds
    "receivedreceiverrecentlyrechargerecitalsreclinerrecorderrecovery"  // received receiver recently recharge recitals recliner recorder recovery
    "recycledredesignredirectredwoodsrefereesreflectsregattasregional"  // recycled redesign redirect redwoods referees reflects regattas regional
    "registerregularsrehearsereindeerrelativerelaxingrelevantreliable"  // register regulars rehearse reindeer relative relaxing relevant reliable
    "remediesrememberreminderremotelyrenownedrepairedrepeatedreporter"  // remedies remember reminder remotely renowned repaired repeated reporter
    "rescuersresearchresemblereservedresidentresolvedresourceresponse"  // rescuers research resemble reserved resident resolved resource response
    "restoredretailerretreatsreturnedreunitedrevealedreviewerrewarded"  // restored retailer retreats returned reunited revealed reviewer rewarded
    "rightfulrigorousringsideriverbedroadsideroadsterroadworkrobotics"  // rightful rigorous ringside riverbed roadside roadster roadwork robotics
    "rooftopsroommaterosebudsrosemaryrotatingrotationroutinesrowboats"  // rooftops roommate rosebuds rosemary rotating rotation routines rowboats
    "rucksackrulebooksailboatsamplingsandbanksandwichsapphiresardines"  // rucksack rulebook sailboat sampling sandbank sandwich sapphire sardines
    "saucepanscallopsscenarioschedulescholarsschoonerscissorsscouting"  // saucepan scallops scenario schedule scholars schooner scissors scouting
    "scribblescrolledsculptorseabirdsseagullsseahorseseaplaneseashell"  // scribble scrolled sculptor seabirds seagulls seahorse seaplane seashell
    "seashoreseasonalseasonedseawatersectionsseedlingselectedsemester"  // seashore seasonal seasoned seawater sections seedling selected semester
    "sensiblesentencesentinelseparatesequenceserenadesessionssettings"  // sensible sentence sentinel separate sequence serenade sessions settings
    "settlingshamrocksheltersshelvingshepherdshipmentshipyardshoelace"  // settling shamrock shelters shelving shepherd shipment shipyard shoelace
    "shoppingshortcutshouldershowcaseshowroomshutterssidelinesidewalk"  // shopping shortcut shoulder showcase showroom shutters sideline sidewalk
    "silkwormsimplifysingularsketchesskillfulskylightsleddingslippers"  // silkworm simplify singular sketches skillful skylight sledding slippers
    "smallestsmoothiesnapshotsnorkelssnowballsnowbanksnowdropsnowfall"  // smallest smoothie snapshot snorkels snowball snowbank snowdrop snowfall
    "snowplowsnowshoesoftballsoftnesssolariumsolitudesolutionsomebody"  // snowplow snowshoe softball softness solarium solitude solution somebody
    "somewhatsongbirdsongbooksouthernsouvenirspacioussparklessparrows"  // somewhat songbird songbook southern souvenir spacious sparkles sparrows
    "speakersspeakingspecialsspecificspeckledspectrumspellingspirited"  // speakers speaking specials specific speckled spectrum spelling spirited
    "splashessplendidspoonfulsportingspotlesssprinklesprintedsprinter"  // splashes splendid spoonful sporting spotless sprinkle sprinted sprinter
    "sprocketsquirrelstadiumsstairwaystallionstandardstandingstaplers"  // sprocket squirrel stadiums stairway stallion standard standing staplers
    "starduststarfishstarlingstartersstartingstationssteadilystepping"  // stardust starfish starling starters starting stations steadily stepping
    "sterlingstewardsstickersstimulusstitchedstockpotstopoverstowaway"  // sterling stewards stickers stimulus stitched stockpot stopover stowaway
    "straightstrategystreamerstrengthstrikingstrolledstrongerstudents"  // straight strategy streamer strength striking strolled stronger students
    "studiousstudyingstunningsturgeonsubtitlesubtotalsuburbansuddenly"  // studious studying stunning sturgeon subtitle subtotal suburban suddenly
    "suitablesuitcasesunbeamssundialssunlightsunshinesuperiorsupplied"  // suitable suitcase sunbeams sundials sunlight sunshine superior supplied
    "suppliersuppliessupportssurfacessurprisesurveyorsweaterssweeping"  // supplier supplies supports surfaces surprise surveyor sweaters sweeping
    "switchessycamoresyllabussymbolicsymmetrysympathysymphonysynonyms"  // switches sycamore syllabus symbolic symmetry sympathy symphony synonyms
    "tabletoptadpolestailoredtakeawaytalentedtangibletapestrytaxicabs"  // tabletop tadpoles tailored takeaway talented tangible tapestry taxicabs
    "teacakesteachersteachingteammateteamworkteardropteaspoontelegram"  // teacakes teachers teaching teammate teamwork teardrop teaspoon telegram
    "templatetenacitytendencyterminalterrifictextbooktextilesthankful"  // template tenacity tendency terminal terrific textbook textiles thankful
    "thatchedthimblesthinkersthinkingthirteenthistlesthoroughthousand"  // thatched thimbles thinkers thinking thirteen thistles thorough thousand
    "thrivingthrowingtimelesstimelinetitaniumtoasterstogethertolerant"  // thriving throwing timeless timeline titanium toasters together tolerant
    "toleratetomatoestomorrowtoolshedtortillatortoisetouriststownship"  // tolerate tomatoes tomorrow toolshed tortilla tortoise tourists township
    "toymakertrackingtractiontrailerstrainerstrainingtranquiltransfer"  // toymaker tracking traction trailers trainers training tranquil transfer
    "transmittravelertreasuretreasurytreetopstrekkingtriangletricycle"  // transmit traveler treasure treasury treetops trekking triangle tricycle
    "trilliontrimmingtrinketstripletstrolleystrombonetrophiestropical"  // trillion trimming trinkets triplets trolleys trombone trophies tropical
    "trouserstrufflestrumpetstrustingtugboatstumblingturbinesturnpike"  // trousers truffles trumpets trusting tugboats tumbling turbines turnpike
    "tutorialtutoringtweezerstwentiestwilighttypefaceultimateumbrella"  // tutorial tutoring tweezers twenties twilight typeface ultimate umbrella
    "unafraidunbiasedunbrokenuncommonunderdogunderwayunfoldedunicorns"  // unafraid unbiased unbroken uncommon underdog underway unfolded unicorns
    "uniformsunifyinguniverseunlockedunpackedunspokenuntangleuntapped"  // uniforms unifying universe unlocked unpacked unspoken untangle untapped
    "unveiledupcomingupstairsupstreamutensilsvacationvalidatevalidity"  // unveiled upcoming upstairs upstream utensils vacation validate validity
    "valuablevariablevehiclesvelocityverandasverifiedversionsvertical"  // valuable variable vehicles velocity verandas verified versions vertical
    "vicinityvigilantvillagesvineyardvisitingvisitorsvisuallyvitality"  // vicinity vigilant villages vineyard visiting visitors visually vitality
    "vitaminsvocalistvocationvolcanicvoyagerswaddlingwalkablewalkways"  // vitamins vocalist vocation volcanic voyagers waddling walkable walkways
    "wandererwarblerswardrobewarrantywatchdogwatchfulwateringwaterway"  // wanderer warblers wardrobe warranty watchdog watchful watering waterway
    "wayfarerweekdaysweekendsweightedwelcomedwelcomeswellnesswestward"  // wayfarer weekdays weekends weighted welcomed welcomes wellness westward
    "wetlandswhateverwheneverwhiskerswhistledwhistleswildcatswildlife"  // wetlands whatever whenever whiskers whistled whistles wildcats wildlife
    "windfallwindmillwindsurfwingspanwingtipswirelesswishbonewisteria"  // windfall windmill windsurf wingspan wingtips wireless wishbone wisteria
    "wizardrywonderedwoodlandwoodsmanwoodwindwoodworkworkableworkbook"  // wizardry wondered woodland woodsman woodwind woodwork workable workbook
    "workroomworkshopwrappingwritingsyachtingyearbookyearlingyearlong"  // workroom workshop wrapping writings yachting yearbook yearling yearlong
    "yearningyieldingyoungestyourselfyouthful"  // yearning yielding youngest yourself youthful
    ;

const int kDeviceWordCount = (int)((sizeof(kDeviceWords) - 1) / 8);
static_assert((sizeof(kDeviceWords) - 1) % 8 == 0, "every word must be 8 letters");
static_assert((sizeof(kDeviceWords) - 1) / 8 >= 1024, "at least 1024 words");

}  // namespace ts
